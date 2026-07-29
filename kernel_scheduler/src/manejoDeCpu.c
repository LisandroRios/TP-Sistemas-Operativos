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

static t_pcb* quitarCpuEjecutando(int socketCliente);

// finalizarProceso() se llama tanto desde el camino normal (EXIT/SEG_FAULT/
// INSTRUCCION_INVALIDA, donde el pcb siempre viene de EXEC) como desde las
// cascadas de finalizacion masiva (CPU_DESCONECTADA, IO_DESCONECTADO, BSOD),
// donde el pcb puede estar en cualquier estado (NEW, READY, BLOCK,
// SUSPBLOCK, SUSPREADY). Hace falta el nombre real para loguear la
// transicion tal cual ocurrio.
static const char* nombreEstado(estadoProceso estado) {
    switch(estado) {
        case NEW:       return "NEW";
        case READY:     return "READY";
        case EXEC:      return "EXEC";
        case BLOCK:     return "BLOCK";
        case SUSPBLOCK: return "SUSPBLOCK";
        case SUSPREADY: return "SUSPREADY";
        case EXIT:      return "EXIT";
        default:        return "DESCONOCIDO";
    }
}

void* manejarConexionCpu(int socketCliente) {
    // Recibe un file descriptor de la CPU que se conectó
    static uint32_t cpuId = 0;
    pthread_mutex_lock(&mutexCpuId);
    uint32_t miId = cpuId++;
    pthread_mutex_unlock(&mutexCpuId);

    send(socketCliente, &miId, sizeof(uint32_t), MSG_NOSIGNAL);
    log_info(logger, "## CPU %i Conectada", miId);

    encolarCpu(socketCliente);
    t_op_code op;

    while((op = recibir_operacion(socketCliente)) != -1) {
        bool liberaCpu = true; // por defecto, la mayoria de operaciones sí liberan la CPU
        log_debug(logger, "## [DEBUG] CPU fd=%d - operacion recibida: %d", socketCliente, op);

        switch(op) {
            case CPU_PROCESO_DESALOJADO:
                manejarDesalojo(socketCliente);
                break;
            case CPU_SYSCALL_IO:
                manejarSyscallIO(socketCliente);
                break;
            case CPU_SYSCALL_MUTEX:
                liberaCpu = manejarSyscallMutex(socketCliente);
                break;
            case CPU_SYSCALL_INIT_PROC:
                manejarInitProc(socketCliente);
                liberaCpu = false; // el proceso padre sigue ejecutando en esta CPU
                break;
            case CPU_MEM_ALLOC:
            case CPU_MEM_FREE:
                manejarSyscallMem(socketCliente, op);
                liberaCpu = false; // no ceden la CPU, el proceso sigue ejecutando
                break;
            case CPU_SYSCALL_MEM_ALLOC_PENDIENTE:
                manejarMemAllocPendiente(socketCliente);
                // liberaCpu queda true: el proceso se bloquea, la CPU se libera.
                break;
            default:
                log_error(logger,  "interrupcion desconocida");
        }

        log_debug(logger, "## [DEBUG] CPU fd=%d - libera=%d", socketCliente, liberaCpu);
        if (liberaCpu) {
            encolarCpu(socketCliente);
        }
    }

    log_warning(logger, "## CPU desconectada");

    t_pcb* pcbAfectado = quitarCpuEjecutando(socketCliente);
    if(pcbAfectado != NULL) {
        log_error(logger, "## (%d) CPU desconectada durante la ejecucion - proceso finalizado", pcbAfectado->pid);
        finalizarProceso(pcbAfectado, "CPU_DESCONECTADA");
    }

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

// Saca de cpusEjecutando la entrada correspondiente a este socket. Hay que
// llamarla en TODA transicion que saque a un proceso de EXEC: tanto un
// desalojo completo (quantum/exit/segfault/prioridad/compactacion, en
// manejarDesalojo) como un bloqueo (IO en manejarSyscallIO, o mutex ocupado
// en manejarSyscallMutex). Si un bloqueo no la saca, la entrada vieja queda
// pisando: como hay menos CPUs que dispatchs a lo largo de una corrida, varias
// entradas terminan compartiendo el mismo socket, y la proxima vez que se
// busque "la" entrada de ese socket para removerla (por desalojo real) se
// puede sacar la entrada equivocada, dejando una entrada colgante (con pcb
// ya liberado) y ademas inflando list_size(cpusEjecutando) por encima de la
// cantidad real de CPUs ejecutando. Eso rompe el conteo de
// cpusPendientesDesalojo que usa la compactacion: el contador arranca mas
// alto de lo real y nunca llega a 0, y el RESP_OK que Kernel Memory espera
// para poder compactar no se manda nunca.
static t_pcb* quitarCpuEjecutando(int socketCliente) {
    bool removido = false;
    t_pcb* pcb = NULL;

    pthread_mutex_lock(&mutexCpusEjecutando);
    for(int i = 0; i < list_size(cpusEjecutando); i++) {
        t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
        if(cpuExec->socket == socketCliente) {
            pcb = cpuExec->pcb;
            list_remove(cpusEjecutando, i);
            free(cpuExec);
            removido = true;
            break;
        }
    }
    pthread_mutex_unlock(&mutexCpusEjecutando);

    if(!removido) return NULL; // no habia nada que sacar (ya se habia sacado antes)

    // Cualquier transicion que saque una CPU de cpusEjecutando -no solo el
    // desalojo completo de manejarDesalojo, tambien un bloqueo por IO/mutex/
    // MEM_ALLOC pendiente- cuenta para el desalojo que espera una compactacion
    // en curso. Si esto quedara solo en manejarDesalojo (como estaba antes),
    // una CPU que se bloquea por otro camino justo cuando arranca una
    // compactacion queda contada en cpusPendientesDesalojo pero nunca la
    // decrementa: el contador no llega nunca a 0 y Kernel Memory se queda
    // esperando el RESP_OK para siempre.
    pthread_mutex_lock(&mutexCompactacion);
    if(compactando) {
        cpusPendientesDesalojo--;
        if(cpusPendientesDesalojo == 0) {
            enviar_operacion(socketNotifKernelMemory, RESP_OK);
        }
    }
    pthread_mutex_unlock(&mutexCompactacion);

    return pcb;
}

void manejarDesalojo(int socketCliente) {
    // Recibo pid y motivo
    uint32_t pid;
    uint32_t motivo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &motivo, sizeof(uint32_t), MSG_WAITALL);
    log_debug(logger, "## [DEBUG] Desalojo recibido - pid=%d motivo=%d", pid, motivo);

    quitarCpuEjecutando(socketCliente);

    t_pcb* pcb = buscarPcb(pid);

    if (pcb == NULL) {
        log_error(logger, "## Desalojo recibido para un PID inexistente (%d), motivo %d - se ignora", pid, motivo);
    } else {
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

            case MOTIVO_INSTRUCCION_INVALIDA:
                finalizarProceso(pcb, "INSTRUCCION_INVALIDA");
                break;

            case MOTIVO_MEMORIA_CORRUPTA:
                log_error(logger, "## (%d) Pantallazo azul: memoria corrupta (Memory Stick desconectado)", pid);
                finalizarProceso(pcb, "MEMORIA_CORRUPTA");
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
    }
    // El conteo de cpusPendientesDesalojo ya lo maneja quitarCpuEjecutando()
    // más arriba, sin importar el motivo ni si el pcb existía.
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

// Antes de liberar un pcb hay que asegurarse de que ninguna otra estructura
// lo siga referenciando como "alguien esperando algo": la cola de espera de
// un mutex, la cola de un modulo IO ocupado, o la lista de MEM_ALLOC
// pendientes por fragmentacion. Si quedara una referencia colgante, el
// proximo unlock/fin de IO/reintento de memoria leeria memoria ya liberada.
// Necesario porque MOTIVO_MEMORIA_CORRUPTA puede llegar con el pcb en
// cualquier estado (ver manejarMemoriaCorrupta en manejoDeKM.c), no solo EXEC.
static void limpiarPcbDeEstructuras(t_pcb* pcb) {
    for(int i = 0; i < list_size(scheduler->listaMutex); i++) {
        t_mutex* mutex = list_get(scheduler->listaMutex, i);
        for(int j = 0; j < list_size(mutex->colaEspera); j++) {
            if(list_get(mutex->colaEspera, j) == pcb) {
                list_remove(mutex->colaEspera, j);
                break;
            }
        }
    }

    pthread_mutex_lock(&mutexModulosIO);
    for(int i = 0; i < list_size(listaIO); i++) {
        t_modulo_io* modulo = list_get(listaIO, i);
        int cantidad = queue_size(modulo->cola);
        for(int j = 0; j < cantidad; j++) {
            t_pedido_io* pedido = queue_pop(modulo->cola);
            if(pedido->pcb == pcb) {
                free(pedido);
            } else {
                queue_push(modulo->cola, pedido);
            }
        }
    }
    pthread_mutex_unlock(&mutexModulosIO);

    pthread_mutex_lock(&mutexMemPendientes);
    for(int i = 0; i < list_size(listaMemPendientes); i++) {
        t_pedido_mem_pendiente* pedido = list_get(listaMemPendientes, i);
        if(pedido->pcb == pcb) {
            list_remove(listaMemPendientes, i);
            free(pedido);
            break;
        }
    }
    pthread_mutex_unlock(&mutexMemPendientes);

    // Si está READY, sacarlo de su cola: si no, el dispatcher podría
    // desencolarlo después de liberado.
    pthread_mutex_lock(&mutexDispatcher);
    for(int i = 0; i < scheduler->cantColas; i++) {
        t_queue* cola = scheduler->readyQueues[i];
        int cantidad = queue_size(cola);
        for(int j = 0; j < cantidad; j++) {
            t_pcb* actual = queue_pop(cola);
            if(actual != pcb) queue_push(cola, actual);
        }
    }
    pthread_mutex_unlock(&mutexDispatcher);

    // Si está EXEC, sacar su entrada de cpusEjecutando (mismo motivo).
    pthread_mutex_lock(&mutexCpusEjecutando);
    for(int i = 0; i < list_size(cpusEjecutando); i++) {
        t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
        if(cpuExec->pcb == pcb) {
            list_remove(cpusEjecutando, i);
            free(cpuExec);
            break;
        }
    }
    pthread_mutex_unlock(&mutexCpusEjecutando);
}

void finalizarProceso(t_pcb* pcb, char* motivoTexto) {
    estadoProceso estadoAnterior = pcb->estado;
    pcb->estado = EXIT;
    log_info(logger, "## (%d) Pasa del estado %s al estado EXIT", pcb->pid, nombreEstado(estadoAnterior));
    log_info(logger, "## (%d) finalizó su ejecución con motivo de %s", pcb->pid, motivoTexto);

    limpiarPcbDeEstructuras(pcb);

    while(!list_is_empty(pcb->mutexHolding)) {
        char* nombreMutex = list_get(pcb->mutexHolding, 0);
        unlockMutex(pcb, nombreMutex);
    }
    list_destroy(pcb->mutexHolding);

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
    free(pcb);
}

void manejarSyscallIO(int socketCliente) {
    // Recibo pid y motivo
    uint32_t pid;
    uint8_t tipoIO;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipoIO, sizeof(uint8_t), MSG_WAITALL);
    log_debug(logger, "## [DEBUG] SyscallIO recibida - pid=%d tipo=%d", pid, tipoIO);

    // El proceso se bloquea (SLEEP/STDIN/STDOUT): deja EXEC en esta CPU.
    quitarCpuEjecutando(socketCliente);

    t_pcb* pcb = buscarPcb(pid);
    if (pcb == NULL) {
        log_error(logger, "## SyscallIO recibida para un PID inexistente (%d), tipo %d - se ignora", pid, tipoIO);
        return;
    }

    switch(tipoIO){
        case CPU_SCHED_SLEEP:{
            uint32_t tiempoSleep;
            recv(socketCliente, &tiempoSleep, sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->blockedBy = strdup("SLEEP");
            pcb->generacionBloqueo++;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);
            lanzarTimerSuspension(pid, pcb->generacionBloqueo);

            t_modulo_io* modulo = buscarModulo(SCHED_IO_SLEEP);
            if (modulo == NULL) {
                log_error(logger, "## (%d) Pidio SLEEP pero no hay modulo IO tipo SLEEP conectado", pid);
                return;
            }
            // Si está ocupado el módulo, mandamos el proceso a la cola, sino le mandamos la operacion
            if(modulo->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tiempo      = tiempoSleep;
                queue_push(modulo->cola, pedido);
            } else {
                modulo->ocupado = true;
                modulo->pcbEnCurso = pcb;
                t_op_code codigoOp = SCHED_IO_SLEEP;
                send(modulo->socket, &codigoOp,     sizeof(t_op_code), MSG_NOSIGNAL);
                send(modulo->socket, &pid,          sizeof(uint32_t), MSG_NOSIGNAL);
                send(modulo->socket, &tiempoSleep,  sizeof(uint32_t), MSG_NOSIGNAL);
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
            pcb->blockedBy = strdup("STDIN");
            pcb->generacionBloqueo++;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);
            lanzarTimerSuspension(pid, pcb->generacionBloqueo);

            t_modulo_io* moduloSTDIN = buscarModulo(SCHED_IO_STDIN);
            if (moduloSTDIN == NULL) {
                log_error(logger, "## (%d) Pidio STDIN pero no hay modulo IO tipo STDIN conectado", pid);
                return;
            }
            if(moduloSTDIN->ocupado) {
                t_pedido_io* pedido  = malloc(sizeof(t_pedido_io));
                pedido->pcb          = pcb;
                pedido->tamanio      = tamanio;
                queue_push(moduloSTDIN->cola, pedido);
            } else {
                moduloSTDIN->ocupado = true;
                moduloSTDIN->pcbEnCurso = pcb;
                t_op_code codigoOp = SCHED_IO_STDIN;
                send(moduloSTDIN->socket, &codigoOp,      sizeof(t_op_code), MSG_NOSIGNAL);
                send(moduloSTDIN->socket, &pid,           sizeof(uint32_t), MSG_NOSIGNAL);
                send(moduloSTDIN->socket, &tamanio,       sizeof(uint32_t), MSG_NOSIGNAL);
            }
            break;
        }
        
        case CPU_SCHED_STDOUT:{
            uint32_t dirLogica;
            uint32_t tamanio;
            recv(socketCliente, &dirLogica,     sizeof(uint32_t), MSG_WAITALL);
            recv(socketCliente, &tamanio,       sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->blockedBy = strdup("STDOUT");
            pcb->generacionBloqueo++;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);
            lanzarTimerSuspension(pid, pcb->generacionBloqueo);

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
            if (moduloSTDOUT == NULL) {
                log_error(logger, "## (%d) Pidio STDOUT pero no hay modulo IO tipo STDOUT conectado", pid);
                free(datos);
                return;
            }
            if(moduloSTDOUT->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tamanio     = tamanio;
                queue_push(moduloSTDOUT->cola, pedido);
            }
            else {
                moduloSTDOUT->ocupado = true;
                moduloSTDOUT->pcbEnCurso = pcb;
                t_op_code codigoOp = SCHED_IO_STDOUT;
                send(moduloSTDOUT->socket, &codigoOp,    sizeof(t_op_code), MSG_NOSIGNAL);
                send(moduloSTDOUT->socket, &pid,         sizeof(uint32_t), MSG_NOSIGNAL);
                enviar_buffer(moduloSTDOUT->socket, datos, size);
            }
            free(datos);
            break;
        }
    }
}

bool manejarSyscallMutex(int socketCliente) {
    uint32_t pid;
    uint8_t tipo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipo, sizeof(uint8_t), MSG_WAITALL);
    char* nombreMutex = recibir_string(socketCliente);
    log_debug(logger, "## [DEBUG] SyscallMutex recibida - pid=%d tipo=%d mutex=%s", pid, tipo, nombreMutex);

    t_pcb* pcb = buscarPcb(pid);
    if (pcb == NULL) {
        log_error(logger, "## SyscallMutex recibida para un PID inexistente (%d)", pid);
        if (tipo == MUTEX_LOCK) {
            // La CPU va a estar esperando SCHED_RESP_MUTEX_LOCK: hay que contestarle
            // igual para no dejarla colgada esperando una confirmación que nunca llegaría.
            uint8_t bloqueoU8 = 0;
            enviar_operacion(socketCliente, SCHED_RESP_MUTEX_LOCK);
            send(socketCliente, &bloqueoU8, sizeof(uint8_t), MSG_NOSIGNAL);
        }
        free(nombreMutex);
        quitarCpuEjecutando(socketCliente); // se libera igual, ver return true de abajo
        return true; // estado ya inconsistente: no dejamos la CPU huérfana
    }

    // Default: MUTEX_CREATE y MUTEX_UNLOCK nunca bloquean al proceso, sigue en la
    // misma CPU (igual que INIT_PROC) => no hay que liberarla/reencolarla.
    bool liberaCpu = false;
    switch(tipo) {
        case MUTEX_CREATE:
            crearMutex(nombreMutex); // Se implementará en el módulo de Semáforos
            break;
        case MUTEX_LOCK: {
            bool bloqueo = lockMutex(pcb, nombreMutex); // true = quedó BLOCK, false = tomó el mutex
            liberaCpu = bloqueo; // si bloqueó, SÍ hay que liberar/reencolar la CPU
            if (bloqueo) {
                quitarCpuEjecutando(socketCliente); // deja EXEC en esta CPU
            }
            uint8_t bloqueoU8 = bloqueo ? 1 : 0;
            enviar_operacion(socketCliente, SCHED_RESP_MUTEX_LOCK);
            send(socketCliente, &bloqueoU8, sizeof(uint8_t), MSG_NOSIGNAL);
            break;
        }
        case MUTEX_UNLOCK:
            unlockMutex(pcb, nombreMutex); // Se implementará en el módulo de Semáforos
            break;
    }
    free(nombreMutex);
    return liberaCpu;
}

// MEM_ALLOC/MEM_FREE: la CPU nunca cede el control para estas instrucciones (no bloquean),
// así que esta funcion solo reenvia el pedido a Kernel Memory por el socket persistente
// del Scheduler y devuelve la misma respuesta (RESP_OK/RESP_ERROR) a la CPU.
void manejarSyscallMem(int socketCliente, t_op_code tipo) {
    uint32_t pid;
    int idSegmento;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &idSegmento, sizeof(int), MSG_WAITALL);

    uint32_t tamanio = 0;
    if (tipo == CPU_MEM_ALLOC) {
        recv(socketCliente, &tamanio, sizeof(uint32_t), MSG_WAITALL);
    }
    log_debug(logger, "## [DEBUG] SyscallMem recibida - pid=%d tipo=%d segmento=%d tamanio=%d",
              pid, tipo, idSegmento, tamanio);

    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, tipo);
    send(socketKernelMemory, &pid, sizeof(uint32_t), 0);
    send(socketKernelMemory, &idSegmento, sizeof(int), 0);
    if (tipo == CPU_MEM_ALLOC) {
        send(socketKernelMemory, &tamanio, sizeof(uint32_t), 0);
    }
    t_op_code respuesta;
    recv(socketKernelMemory, &respuesta, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);

    send(socketCliente, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
}

// La CPU nos avisa que el proceso quedó bloqueado esperando que Kernel Memory
// pueda crear un segmento que no entraba por fragmentación (ya se disparó una
// compactación en segundo plano). Guardamos el pedido (pid, id de segmento,
// tamaño) para reintentarlo más adelante, cuando llegue el aviso de memoria
// nueva (ver intentarRetomarMemAllocPendientes en manejoDeKM.c).
void manejarMemAllocPendiente(int socketCliente) {
    uint32_t pid;
    int idSegmento;
    uint32_t tamanio;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &idSegmento, sizeof(int), MSG_WAITALL);
    recv(socketCliente, &tamanio, sizeof(uint32_t), MSG_WAITALL);
    log_debug(logger, "## [DEBUG] MemAllocPendiente recibido - pid=%d segmento=%d tamanio=%d",
              pid, idSegmento, tamanio);

    quitarCpuEjecutando(socketCliente); // el proceso deja EXEC en esta CPU

    t_pcb* pcb = buscarPcb(pid);
    if (pcb == NULL) {
        log_error(logger, "## MemAllocPendiente recibido para un PID inexistente (%d) - se ignora", pid);
        return;
    }

    pcb->estado = BLOCK;
    if (pcb->blockedBy != NULL) free(pcb->blockedBy);
    pcb->blockedBy = strdup("MEM_ALLOC");
    // No lanzamos timer de suspension para este bloqueo (ver limitaciones en
    // el markdown de fixes), pero igual incrementamos la generacion: si habia
    // un timer viejo de un bloqueo anterior (SLEEP/STDIN/STDOUT/mutex) todavia
    // corriendo en segundo plano, esto lo invalida para que no confunda este
    // bloqueo nuevo con el que lo lanzó.
    pcb->generacionBloqueo++;
    log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);

    t_pedido_mem_pendiente* pedido = malloc(sizeof(t_pedido_mem_pendiente));
    pedido->pcb = pcb;
    pedido->idSegmento = idSegmento;
    pedido->tamanio = tamanio;

    pthread_mutex_lock(&mutexMemPendientes);
    list_add(listaMemPendientes, pedido);
    pthread_mutex_unlock(&mutexMemPendientes);
}