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
                intentarDesuspenderProcesos();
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
    if(a->prioridad != b->prioridad) return a->prioridad < b->prioridad;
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

void intentarDesuspenderProcesos() {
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

        pthread_mutex_lock(&mutexSocketKM);
        enviar_operacion(socketKernelMemory, SCHED_DESSUSPENDER_PROCESO);
        send(socketKernelMemory, &pcb->pid, sizeof(uint32_t), 0);
        t_op_code resp_km;
        recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
        pthread_mutex_unlock(&mutexSocketKM);

        if(resp_km == RESP_OK) {
            pcb->estado = READY;
            log_info(logger, "## (%d) Pasa del estado SUSPREADY al estado READY", pcb->pid);
            encolarEnReady(pcb);
        }
        // con RESP_ERROR sigue en SUSPREADY: no cortamos, seguimos con el siguiente
    }

    list_destroy(suspendidos);
}