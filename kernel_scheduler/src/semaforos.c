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

void crearMutex(char* nombre) {
    t_mutex* mutex      = malloc(sizeof(t_mutex));
    mutex->nombre       = strdup(nombre);
    mutex->ownerPid     = -1;
    mutex->colaEspera   = list_create();

    list_add(scheduler->listaMutex, mutex);
    log_info(logger, "## Mutex %s creado", nombre);
}

bool lockMutex(t_pcb* pcb, char* nombre) {

    t_mutex* mutex = buscarMutex(nombre);
    if (mutex == NULL) {
        log_error(logger, "## (%d) MUTEX_LOCK sobre mutex inexistente: %s", pcb->pid, nombre);
        return false;
    }

    log_debug(logger, "## [DEBUG] (%d) intenta tomar Mutex %s - ownerPid actual: %d", pcb->pid, nombre, mutex->ownerPid);

    if(mutex->ownerPid == -1) {
        // mutex libre, lo tomamos
        mutex->ownerPid = pcb->pid;
        pcb->mutexHolding = strdup(nombre);
        log_info(logger, "## (%d) Toma el Mutex %s", pcb->pid, nombre);
        return false;
    } else {
        // mutex ocupado, el proceso pasa a BLOCK
        pcb->estado = BLOCK;
        pcb->blockedBy = strdup(nombre);
        pcb->generacionBloqueo++;
        list_add(mutex->colaEspera, pcb);

        // herencia de prioridades
        t_pcb* dueño = buscarPcb(mutex->ownerPid);
        if (dueño == NULL) {
            log_error(logger, "## Mutex %s con ownerPid %d inexistente en listaPcbs", nombre, mutex->ownerPid);
        } else {
            int prioridadDueño = (dueño->prioridadTemporal != -1) ? dueño->prioridadTemporal : dueño->prioridad;

            if(pcb->prioridad < prioridadDueño) {
                dueño->prioridadTemporal = pcb->prioridad;
                log_info(logger, "## %d Cambio de prioridad: %d - %d", dueño->pid, prioridadDueño, pcb->prioridad);
            }
        }
        log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pcb->pid);
        lanzarTimerSuspension(pcb->pid, pcb->generacionBloqueo);
        return true;
    }
}

void unlockMutex(t_pcb* pcb, char* nombre) {
    t_mutex* mutex = buscarMutex(nombre);
    if (mutex == NULL) {
        log_error(logger, "## (%d) MUTEX_UNLOCK sobre mutex inexistente: %s", pcb->pid, nombre);
        return;
    }

    log_info(logger, "## (%d) Libera el Mutex %s", pcb->pid, nombre);

    // restaurar prioridad temporal
    if(pcb->prioridadTemporal != -1) {
        log_info(logger, "## %d Cambio de prioridad: %d - %d", pcb->pid, pcb->prioridadTemporal, pcb->prioridad);
        pcb->prioridadTemporal = -1;
    }

    mutex->ownerPid = -1;
    free(pcb->mutexHolding);
    pcb->mutexHolding = NULL;

    if(!list_is_empty(mutex->colaEspera)) {
        // buscar el de mayor prioridad (menor numero)
        int indiceMejor = 0;
        t_pcb* siguiente = list_get(mutex->colaEspera, 0);
        for(int i = 1; i < list_size(mutex->colaEspera); i++) {
            t_pcb* candidato = list_get(mutex->colaEspera, i);
            if(prioridadEfectiva(candidato) < prioridadEfectiva(siguiente)) {
                siguiente   = candidato;
                indiceMejor = i;
            }
        }

        list_remove(mutex->colaEspera, indiceMejor);

        mutex->ownerPid = siguiente->pid;
        siguiente->mutexHolding = strdup(nombre);
        siguiente->blockedBy = NULL;

        log_info(logger, "## (%d) Toma el Mutex %s", siguiente->pid, nombre);

        // Misma carrera que en fin de IO: chequeamos bajo lock si el timer de
        // suspension ya lo paso a SUSPBLOCK antes de decidir a donde va.
        pthread_mutex_lock(&mutexListaPcbs);
        bool estabaSuspendido = (siguiente->estado == SUSPBLOCK);
        siguiente->estado = estabaSuspendido ? SUSPREADY : READY;
        pthread_mutex_unlock(&mutexListaPcbs);

        if(estabaSuspendido) {
            log_info(logger, "## (%d) Pasa del estado SUSPBLOCK al estado SUSPREADY", siguiente->pid);
            // Mismo criterio que en fin de IO: probamos desuspenderlo ya
            // mismo contra la memoria actual (ver intentarDesuspenderUno).
            intentarDesuspenderUno(siguiente);
        } else {
            log_info(logger, "## (%d) Pasa del estado BLOCK al estado READY", siguiente->pid);
            cancelarTimerSuspension(siguiente->pid);
            encolarEnReady(siguiente);
        }
    }
}

t_mutex* buscarMutex(char* nombre) {
    for(int i = 0; i < list_size(scheduler->listaMutex); i++){
        t_mutex* mutex = list_get(scheduler->listaMutex, i);
        if(strcmp(mutex->nombre, nombre) == 0) return mutex;
    }
    return NULL;
}