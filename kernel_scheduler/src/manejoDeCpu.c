#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <utils/utils.h>


#include "main.h"
#include "manejoDeCpu.h"
#include "manejoDeIO.h"
#include "planificador.h"
#include "semaforos.h"
#include "manejoDeKM.h"

void* manejarConexionCpu(int socketCliente) { 
    // Recibe un file descriptor de la CPU que se conectó
    static uint32_t cpuId = 0;
    pthread_mutex_lock(&mutexCpuId);
    uint32_t miId = cpuId++;
    pthread_mutex_unlock(&mutexCpuId);

    send(socketCliente, &miId, sizeof(uint32_t), 0);
    log_info(logger, "## CPU %i Conectada", miId);

    encolarCpu(socketCliente);
    t_op_code op;
    
    while((op = recibir_operacion(socketCliente)) != -1) {
        switch(op) {
            case CPU_PROCESO_DESALOJADO:
                manejarDesalojo(socketCliente);
                break;
            case CPU_SYSCALL_IO:
                manejarSyscallIO(socketCliente);
                break;
            case CPU_SYSCALL_MUTEX:
                manejarSyscallMutex(socketCliente);
                break;
            case CPU_SYSCALL_INIT_PROC:
                manejarInitProc(socketCliente);
                break;
            default:
                log_error(logger,  "interrupcion desconocida");
        }

        encolarCpu(socketCliente);
    }

    log_warning(logger, "## CPU desconectada");
    return NULL;
}

void encolarCpu(int socketCliente) {
    int* punteroFdSocket = malloc(sizeof(int));
    *punteroFdSocket     = socketCliente; // para pasar puntero a queue_push y no un int

    pthread_mutex_lock(&mutexDispatcher);
    queue_push(cpuLibres, punteroFdSocket);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
}

void manejarDesalojo(int socketCliente) {
    // Recibo pid y motivo
    uint32_t pid;
    uint32_t motivo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &motivo, sizeof(uint32_t), MSG_WAITALL);

    // Sacamos a la CPU de la lista de CPUs ejecutando
    pthread_mutex_lock(&mutexCpusEjecutando);
    for(int i = 0; i < list_size(cpusEjecutando); i++) {
        t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
        if(cpuExec->socket == socketCliente) {
            list_remove(cpusEjecutando, i);
            free(cpuExec);
            break;
        }
    }
    pthread_mutex_unlock(&mutexCpusEjecutando);

    t_pcb* pcb = buscarPcb(pid);

    switch(motivo) {
        case MOTIVO_FIN_QUANTUM:
            log_info(logger, "## (%d) - Desalojado por fin de quantum", pid);
            pcb->estado = READY;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado READY", pid);
            encolarEnReady(pcb);
            break;

        case MOTIVO_EXIT:
            finalizarProceso(pcb, "EXIT");
            break;

        case MOTIVO_SEG_FAULT:
            finalizarProceso(pcb, "SEG_FAULT");
            break;

        case MOTIVO_PRIORIDAD: // tenemos que definirlo para cuando nos llega que fue desalojado porque habia un proceso de mas prioridad.
            log_info(logger, "## (%d) Pasa del estado EXEC al estado READY", pid);
            encolarEnReady(pcb); // Lo volvemos a meter en READY
            break;
        case MOTIVO_COMPACTACION:
            log_info(logger, "## (%d) Pasa del estado EXEC al estado READY", pid);
            encolarAlPrincipioDeReady(pcb);
            break;
    }

    // sin importar el motivo: si estamos compactando decrementamos el contador
    pthread_mutex_lock(&mutexCompactacion);
    if(compactando) {
        cpusPendientesDesalojo--;
        if(cpusPendientesDesalojo == 0) {
            enviar_operacion(socketNotifKernelMemory, RESP_OK);
        }
    }
    pthread_mutex_unlock(&mutexCompactacion);
}

void manejarInitProc(int socketCliente) {
    uint32_t pidPadre;
    uint32_t prioridad;
    recv(socketCliente, &pidPadre, sizeof(uint32_t), MSG_WAITALL);
    char* scriptPath = recibir_string(socketCliente);
    recv(socketCliente, &prioridad, sizeof(uint32_t), MSG_WAITALL);
    
    // Creamos proceso hijo
    t_pcb* nuevoPcb = crearPcb(scheduler->nextPid++, scriptPath, prioridad);

    // Avisamos a kernelMemory
    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, SCHED_CREAR_PROCESO);
    send(socketKernelMemory, &nuevoPcb->pid, sizeof(uint32_t), 0);
    enviar_string(socketKernelMemory, scriptPath);
    t_op_code resp_km;
    recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);
    if (resp_km != RESP_OK) {
        log_error(logger, "## KM no pudo crear el proceso %d (resp: %d)", nuevoPcb->pid, resp_km);
    }
    // Admitimos el proceso nuevo
    admitirProceso(scheduler, nuevoPcb);

    free(scriptPath);
}

void finalizarProceso(t_pcb* pcb, char* motivoTexto) {
    pcb->estado = EXIT;
    log_info(logger, "## (%d) Pasa del estado EXEC al estado EXIT", pcb->pid);
    log_info(logger, "## (%d) finalizó su ejecución con motivo de %s", pcb->pid, motivoTexto);

    if(pcb->mutexHolding != NULL) {
        unlockMutex(pcb, pcb->mutexHolding);
    }

    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, SCHED_FINALIZAR_PROCESO);
    send(socketKernelMemory, &pcb->pid, sizeof(uint32_t), 0);
    t_op_code resp_km;
    recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);
    if (resp_km != RESP_OK) {
        log_error(logger, "## KM no pudo finalizar el proceso %d (resp: %d)", pcb->pid, resp_km);
    }

    eliminarPcb(pcb->pid);

    free(pcb->scriptPath);
    if(pcb->blockedBy != NULL) free(pcb->blockedBy);
    if(pcb->mutexHolding != NULL) free(pcb->mutexHolding);
    free(pcb);
}

void manejarSyscallIO(int socketCliente) {
    // Recibo pid y motivo
    uint32_t pid;
    uint8_t tipoIO;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipoIO, sizeof(uint8_t), MSG_WAITALL);

    t_pcb* pcb = buscarPcb(pid);

    switch(tipoIO){
        case CPU_SCHED_SLEEP:{
            uint32_t tiempoSleep;
            recv(socketCliente, &tiempoSleep, sizeof(uint32_t), MSG_WAITALL);
            
            pcb->estado = BLOCK;
            pcb->blockedBy = "SLEEP";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);
            
            t_modulo_io* modulo = buscarModulo(SCHED_IO_SLEEP);
            // Si está ocupado el módulo, mandamos el proceso a la cola, sino le mandamos la operacion
            if(modulo->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tiempo      = tiempoSleep;
                queue_push(modulo->cola, pedido);
            } else {
                modulo->ocupado = true;
                t_op_code codigoOp = SCHED_IO_SLEEP;
                send(modulo->socket, &codigoOp,     sizeof(t_op_code),  0);
                send(modulo->socket, &pid,          sizeof(uint32_t),   0);
                send(modulo->socket, &tiempoSleep,  sizeof(uint32_t),   0);
            }
            break;
        }

        case CPU_SCHED_STDIN:{
            uint32_t dirLogica;
            uint32_t tamanio;
            recv(socketCliente, &dirLogica, sizeof(uint32_t), MSG_WAITALL);
            recv(socketCliente, &tamanio,   sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->dirLogica = dirLogica;
            pcb->blockedBy = "STDIN";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);

            t_modulo_io* moduloSTDIN = buscarModulo(SCHED_IO_STDIN);
            if(moduloSTDIN->ocupado) {
                t_pedido_io* pedido  = malloc(sizeof(t_pedido_io));
                pedido->pcb          = pcb;
                pedido->tamanio      = tamanio;
                queue_push(moduloSTDIN->cola, pedido);
            } else {
                moduloSTDIN->ocupado = true;
                t_op_code codigoOp = SCHED_IO_STDIN;
                send(moduloSTDIN->socket, &codigoOp,      sizeof(t_op_code), 0);
                send(moduloSTDIN->socket, &pid,           sizeof(uint32_t),  0);
                send(moduloSTDIN->socket, &tamanio,       sizeof(uint32_t),  0);
            }
            break;
        }
        
        case CPU_SCHED_STDOUT:{
            uint32_t dirLogica;
            uint32_t tamanio;
            recv(socketCliente, &dirLogica,     sizeof(uint32_t), MSG_WAITALL);
            recv(socketCliente, &tamanio,       sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->blockedBy = "STDOUT";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);

            // Enviamos datos a Kernel Memory
            pthread_mutex_lock(&mutexSocketKM);
            t_op_code codigoOp = SCHED_MEM_LEER;
            send(socketKernelMemory, &codigoOp,     sizeof(t_op_code), 0);
            send(socketKernelMemory, &pid,          sizeof(uint32_t),  0);
            send(socketKernelMemory, &dirLogica,    sizeof(uint32_t),  0);
            send(socketKernelMemory, &tamanio,      sizeof(uint32_t),  0);

            // Recibimos datos de Kernel Memory
            int size;
            void* datos = recibir_buffer(&size, socketKernelMemory);
            pthread_mutex_unlock(&mutexSocketKM);
            // Mandamos datos al modulo IO
            t_modulo_io* moduloSTDOUT = buscarModulo(SCHED_IO_STDOUT);
            if(moduloSTDOUT->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tamanio     = tamanio;
                queue_push(moduloSTDOUT->cola, pedido);
            }
            else {
                moduloSTDOUT->ocupado = true;
                t_op_code codigoOp = SCHED_IO_STDOUT;
                send(moduloSTDOUT->socket, &codigoOp,    sizeof(t_op_code),   0);
                send(moduloSTDOUT->socket, &pid,         sizeof(uint32_t),    0);
                enviar_buffer(moduloSTDOUT->socket, datos, size);
            }
            free(datos);
            break;
        }
    }
}

void manejarSyscallMutex(int socketCliente) {
    uint32_t pid;
    uint8_t tipo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipo, sizeof(uint8_t), MSG_WAITALL);
    char* nombreMutex = recibir_string(socketCliente);

    t_pcb* pcb = buscarPcb(pid);

    switch(tipo) {
        case MUTEX_CREATE:
            crearMutex(nombreMutex); // Se implementará en el módulo de Semáforos
            break;
        case MUTEX_LOCK:
            lockMutex(pcb, nombreMutex); // Se implementará en el módulo de Semáforos
            break;
        case MUTEX_UNLOCK:
            unlockMutex(pcb, nombreMutex); // Se implementará en el módulo de Semáforos
            break;
    }
    free(nombreMutex);
}