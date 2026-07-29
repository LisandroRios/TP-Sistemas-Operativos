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

void iniciarDesalojoPorCompactacion();
void finalizarCompactacion();
void intentarDesuspenderProcesos();
void intentarRetomarMemAllocPendientes();
bool intentarDesuspenderUno(t_pcb* pcb);

void* escucharKernelMemory(void* arg) {
    t_op_code op;
    while((op = recibir_operacion(socketNotifKernelMemory)) != -1) {
        switch(op) {
            case MEM_NOTIFICAR_COMPACTACION:
                iniciarDesalojoPorCompactacion();
                break;
            case MEM_FIN_COMPACTACION:
                finalizarCompactacion();
                break;
            case MEM_NUEVA_MEMORIA:
                // Primero los MEM_ALLOC bloqueados por fragmentación (ya
                // perdieron su CPU, están mid-ejecución esperando), después
                // los procesos suspendidos de verdad (SUSP_READY). Orden
                // arbitrario entre los dos grupos: el enunciado no lo especifica.
                intentarRetomarMemAllocPendientes();
                intentarDesuspenderProcesos();
                break;
            case MEM_MEMORIA_CORRUPTA:
                manejarMemoriaCorrupta();
                break;
            default:
                log_warning(logger, "## Operacion desconocida de Kernel Memory: %d", op);
                break;
        }
    }
    log_error(logger, "## Se perdió la conexión con Kernel Memory");
    return NULL;
}

bool avisarSuspensionAKM(uint32_t pid) {
    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, SCHED_SUSPENDER_PROCESO);
    send(socketKernelMemory, &pid, sizeof(uint32_t), 0);
    t_op_code resp_km;
    recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);

    if (resp_km != RESP_OK) {
        log_error(logger, "## KM no pudo suspender el proceso %d (resp: %d)", pid, resp_km);
        return false;
    }
    return true;
}

void iniciarDesalojoPorCompactacion() {
    pthread_mutex_lock(&mutexCompactacion);
    compactando = true;
    pthread_mutex_unlock(&mutexCompactacion);

    log_info(logger, "## Inicio de compactación");

    pthread_mutex_lock(&mutexCpusEjecutando);
    cpusPendientesDesalojo = list_size(cpusEjecutando);

    if(cpusPendientesDesalojo == 0) {
        // no hay CPUs ejecutando, confirmamos desalojo directo
        pthread_mutex_unlock(&mutexCpusEjecutando);
        enviar_operacion(socketNotifKernelMemory, RESP_OK);
        return;
    }

    for(int i = 0; i < list_size(cpusEjecutando); i++) {
        t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
        uint32_t motivo = MOTIVO_COMPACTACION;
        enviar_operacion(cpuExec->socket, SCHED_INTERRUPCION_CPU);
        send(cpuExec->socket, &cpuExec->pcb->pid, sizeof(uint32_t), 0);
        send(cpuExec->socket, &motivo, sizeof(uint32_t), 0);
    }
    pthread_mutex_unlock(&mutexCpusEjecutando);
}

void finalizarCompactacion() {
    log_info(logger, "## Fin de compactación");

    pthread_mutex_lock(&mutexCompactacion);
    compactando = false;
    pthread_mutex_unlock(&mutexCompactacion);

    pthread_mutex_lock(&mutexDispatcher);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
}

// Prioridad (0 = maxima) y, a igual prioridad, mayor tiempo suspendido
// primero (tiempoSuspension mas chico = suspendido hace mas tiempo).
static bool vaAntes(t_pcb* a, t_pcb* b) {
    int prioridadA = prioridadEfectiva(a);
    int prioridadB = prioridadEfectiva(b);
    if(prioridadA != prioridadB) return prioridadA < prioridadB;
    return a->tiempoSuspension < b->tiempoSuspension;
}

// Bubble sort manual, mismo estilo que consolidar_huecos() en Kernel Memory.
static void ordenarPorPrioridadYTiempo(t_list* suspendidos) {
    for(int i = 0; i < list_size(suspendidos) - 1; i++) {
        for(int j = 0; j < list_size(suspendidos) - 1 - i; j++) {
            t_pcb* actual    = list_get(suspendidos, j);
            t_pcb* siguiente = list_get(suspendidos, j + 1);
            if(!vaAntes(actual, siguiente)) {
                list_replace(suspendidos, j,     siguiente);
                list_replace(suspendidos, j + 1, actual);
            }
        }
    }
}

// Intenta desuspender un pcb puntual (ya en SUSP. READY): le pide a Kernel
// Memory que le recree los segmentos contra la memoria que YA existe ahora
// mismo. Si entra, lo pasa a READY. Devuelve true si se pudo.
//
// Se usa en dos situaciones:
//  - Desde intentarDesuspenderProcesos() (el batch, disparado por
//    MEM_NUEVA_MEMORIA), recorriendo todos los SUSP. READY en orden de
//    prioridad.
//  - Apenas un proceso suspendido termina la IO/mutex que lo tenía en
//    SUSPBLOCK (ver manejarFinIO / unlockMutex): en ese momento no se re-
//    intenta el batch completo, alcanza con probar a este proceso puntual
//    contra la memoria actual. Cualquier otro SUSP.READY que ya entrara con
//    esa misma memoria ya se habría desuspendido en un batch anterior (el
//    disparado cuando esa memoria se liberó); si sigue ahí es porque no
//    entra, y volver a intentarlo no cambia nada.
bool intentarDesuspenderUno(t_pcb* pcb) {
    // DEBUG-RACE: instrumentacion temporal para cazar la carrera donde KM
    // responde RESP_ERROR ("No hay espacio para des-suspender") pero el
    // proceso igual termina en READY/EXEC. Sacar una vez identificada la causa.
    log_debug(logger, "## [DEBUG-RACE] (%d) entrando a intentarDesuspenderUno - hilo=%lu estado_actual=%d",
              pcb->pid, (unsigned long)pthread_self(), pcb->estado);

    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, SCHED_DESSUSPENDER_PROCESO);
    send(socketKernelMemory, &pcb->pid, sizeof(uint32_t), 0);
    t_op_code resp_km;
    recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);

    log_debug(logger, "## [DEBUG-RACE] (%d) respuesta de KM = %d (RESP_OK=%d, RESP_ERROR=%d) - hilo=%lu",
              pcb->pid, resp_km, RESP_OK, RESP_ERROR, (unsigned long)pthread_self());

    if(resp_km == RESP_OK) {
        pcb->estado = READY;
        log_info(logger, "## (%d) Pasa del estado SUSPREADY al estado READY", pcb->pid);
        encolarEnReady(pcb);
        return true;
    }
    log_debug(logger, "## [DEBUG-RACE] (%d) se queda en SUSPREADY (estado post-intento=%d) - hilo=%lu",
              pcb->pid, pcb->estado, (unsigned long)pthread_self());
    return false; // sigue en SUSPREADY
}

void intentarDesuspenderProcesos() {
    // DEBUG-RACE: ver si el batch (disparado por MEM_NUEVA_MEMORIA) se pisa
    // con un intentarDesuspenderUno individual disparado por fin de IO/mutex.
    log_debug(logger, "## [DEBUG-RACE] intentarDesuspenderProcesos (batch) arrancando - hilo=%lu",
              (unsigned long)pthread_self());

    // Defensivo: si justo estamos compactando, no tocamos memoria en el medio.
    pthread_mutex_lock(&mutexCompactacion);
    bool enCompactacion = compactando;
    pthread_mutex_unlock(&mutexCompactacion);
    if(enCompactacion) {
        return;
    }

    // Copiamos los punteros de los suspendidos y soltamos el mutex antes de
    // hablar por red con Kernel Memory (no hay que mantener el lock durante I/O).
    pthread_mutex_lock(&mutexListaPcbs);
    t_list* suspendidos = list_create();
    for(int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* pcb = list_get(listaPcbs, i);
        if(pcb->estado == SUSPREADY) {
            list_add(suspendidos, pcb);
        }
    }
    pthread_mutex_unlock(&mutexListaPcbs);

    ordenarPorPrioridadYTiempo(suspendidos);

    for(int i = 0; i < list_size(suspendidos); i++) {
        t_pcb* pcb = list_get(suspendidos, i);
        intentarDesuspenderUno(pcb);
        // con RESP_ERROR sigue en SUSPREADY: no cortamos, seguimos con el siguiente
    }

    list_destroy(suspendidos);
}

// Mismo criterio de orden que ordenarPorPrioridadYTiempo: prioridad primero
// y, a igual prioridad, el que llegó antes a la lista (FIFO por orden de
// insercion, ya que un bubble sort estable no reordena elementos iguales).
static bool pedidoVaAntes(t_pedido_mem_pendiente* a, t_pedido_mem_pendiente* b) {
    return prioridadEfectiva(a->pcb) < prioridadEfectiva(b->pcb);
}

static void ordenarPedidosPorPrioridad(t_list* pedidos) {
    for(int i = 0; i < list_size(pedidos) - 1; i++) {
        for(int j = 0; j < list_size(pedidos) - 1 - i; j++) {
            t_pedido_mem_pendiente* actual    = list_get(pedidos, j);
            t_pedido_mem_pendiente* siguiente = list_get(pedidos, j + 1);
            if(!pedidoVaAntes(actual, siguiente)) {
                list_replace(pedidos, j,     siguiente);
                list_replace(pedidos, j + 1, actual);
            }
        }
    }
}

// Reintenta, en orden de prioridad, los MEM_ALLOC que quedaron bloqueados por
// fragmentación externa (ver manejarMemAllocPendiente en manejoDeCpu.c). Si
// Kernel Memory ya puede crear el segmento, el proceso pasa a READY -sigue
// ejecutando en la instrucción siguiente a la del MEM_ALLOC, ya que el PC se
// incrementó antes de bloquearse-. Si sigue sin entrar (otra compactación en
// curso, o alguien más tomó el espacio), se deja en la lista para la próxima
// vez que se libere memoria.
void intentarRetomarMemAllocPendientes() {
    pthread_mutex_lock(&mutexMemPendientes);

    ordenarPedidosPorPrioridad(listaMemPendientes);

    int i = 0;
    while(i < list_size(listaMemPendientes)) {
        t_pedido_mem_pendiente* pedido = list_get(listaMemPendientes, i);

        pthread_mutex_lock(&mutexSocketKM);
        enviar_operacion(socketKernelMemory, CPU_MEM_ALLOC);
        send(socketKernelMemory, &pedido->pcb->pid, sizeof(uint32_t), 0);
        send(socketKernelMemory, &pedido->idSegmento, sizeof(int), 0);
        send(socketKernelMemory, &pedido->tamanio, sizeof(uint32_t), 0);
        t_op_code resp_km;
        recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
        pthread_mutex_unlock(&mutexSocketKM);

        if(resp_km == RESP_OK) {
            t_pcb* pcb = pedido->pcb;
            list_remove(listaMemPendientes, i);
            free(pedido);

            free(pcb->blockedBy);
            pcb->blockedBy = NULL;
            log_info(logger, "## (%d) finalizó espera de memoria y pasa a READY", pcb->pid);
            encolarEnReady(pcb);
            // no incrementamos i: la lista se corrió un lugar
        } else {
            // sigue RESP_PENDIENTE (otra compactación en curso) o RESP_ERROR
            // (perdió la carrera por el espacio): lo dejamos para la próxima.
            i++;
        }
    }

    pthread_mutex_unlock(&mutexMemPendientes);
}

// Kernel Memory detectó que un Memory Stick se cayó a mitad de una operación:
// la memoria quedó corrupta. Según el enunciado esto no afecta solo al
// proceso que lo disparó: hay que finalizar TODOS los procesos y terminar el
// Kernel Scheduler (Blue Screen of Death). El pid recibido es solo
// informativo (identifica qué acceso expuso la corrupción).
void manejarMemoriaCorrupta() {
    uint32_t pid;
    recv(socketNotifKernelMemory, &pid, sizeof(uint32_t), MSG_WAITALL);

    log_error(logger, "## Pantallazo azul: memoria corrupta detectada (disparado por PID %d) - BSOD", pid);

    // Foto de los pcbs vivos: no podemos mantener mutexListaPcbs tomado
    // mientras llamamos finalizarProceso() para cada uno, porque esa función
    // termina llamando a eliminarPcb(), que toma el mismo mutex.
    pthread_mutex_lock(&mutexListaPcbs);
    t_list* aFinalizar = list_create();
    for (int i = 0; i < list_size(listaPcbs); i++) {
        list_add(aFinalizar, list_get(listaPcbs, i));
    }
    pthread_mutex_unlock(&mutexListaPcbs);

    for (int i = 0; i < list_size(aFinalizar); i++) {
        t_pcb* pcb = list_get(aFinalizar, i);
        finalizarProceso(pcb, "BSOD");
    }
    list_destroy(aFinalizar);

    log_error(logger, "## BSOD: Kernel Scheduler finalizado");
    exit(1);
}