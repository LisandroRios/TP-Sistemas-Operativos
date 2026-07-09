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
            default:
                log_warning(logger, "## Operacion desconocida de Kernel Memory: %d", op);
                break;
        }
    }
    log_error(logger, "## Se perdió la conexión con Kernel Memory");
    return NULL;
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