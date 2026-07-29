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

// Recalcula la prioridad heredada de un pcb en base a los mutex que le
// quedan tomados (el de mayor prioridad esperando en la cola de cualquiera
// de ellos), en vez de resetearla directo a -1 al soltar uno solo: podria
// seguir heredando por otro mutex que todavia tiene.
static void recalcularPrioridadTemporal(t_pcb* pcb) {
    int mejor = -1;
    for(int i = 0; i < list_size(pcb->mutexHolding); i++) {
        char* nombreMutex = list_get(pcb->mutexHolding, i);
        t_mutex* mutex = buscarMutex(nombreMutex);
        if(mutex == NULL) continue;

        for(int j = 0; j < list_size(mutex->colaEspera); j++) {
            t_pcb* esperando = list_get(mutex->colaEspera, j);
            if(mejor == -1 || esperando->prioridad < mejor) {
                mejor = esperando->prioridad;
            }
        }
    }
    pcb->prioridadTemporal = mejor;
}

void crearMutex(char* nombre) {
    if(buscarMutex(nombre) != NULL) {
        log_warning(logger, "## Mutex %s ya existe, se ignora la creacion duplicada", nombre);
        return;
    }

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
        list_add(pcb->mutexHolding, strdup(nombre));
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

    // Copia local: el caller de finalizarProceso() pasa el mismo puntero que
    // esta guardado en pcb->mutexHolding (no una copia), y unas lineas mas
    // abajo lo liberamos al sacarlo de esa lista. Sin esta copia, todo lo que
    // sigue usando "nombre" (incluido el log de "Toma el Mutex") lee memoria
    // ya liberada.
    char* nombreLocal = strdup(nombre);

    log_info(logger, "## (%d) Libera el Mutex %s", pcb->pid, nombreLocal);

    // Sacar "nombre" de la lista de mutex que tiene tomados (puede tener
    // otros mas, no asumir que este era el unico)
    for(int i = 0; i < list_size(pcb->mutexHolding); i++) {
        char* tomado = list_get(pcb->mutexHolding, i);
        if(strcmp(tomado, nombreLocal) == 0) {
            list_remove(pcb->mutexHolding, i);
            free(tomado);
            break;
        }
    }

    mutex->ownerPid = -1;

    // Recalcular la herencia de prioridad en base a los mutex que le quedan
    // tomados (no resetear directo a -1: podria seguir heredando por otro).
    int prioridadTemporalAnterior = pcb->prioridadTemporal;
    recalcularPrioridadTemporal(pcb);
    if(prioridadTemporalAnterior != pcb->prioridadTemporal) {
        log_info(logger, "## %d Cambio de prioridad: %d - %d", pcb->pid,
                 prioridadTemporalAnterior, (pcb->prioridadTemporal != -1) ? pcb->prioridadTemporal : pcb->prioridad);
    }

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
        list_add(siguiente->mutexHolding, strdup(nombreLocal));
        free(siguiente->blockedBy);
        siguiente->blockedBy = NULL;

        log_info(logger, "## (%d) Toma el Mutex %s", siguiente->pid, nombreLocal);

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
            // DEBUG-RACE: marcar este call site (unlockMutex) para distinguirlo
            // del batch de intentarDesuspenderProcesos en el log.
            log_debug(logger, "## [DEBUG-RACE] (%d) llamando intentarDesuspenderUno desde unlockMutex - hilo=%lu",
                      siguiente->pid, (unsigned long)pthread_self());
            intentarDesuspenderUno(siguiente);
        } else {
            log_info(logger, "## (%d) Pasa del estado BLOCK al estado READY", siguiente->pid);
            cancelarTimerSuspension(siguiente->pid);
            encolarEnReady(siguiente);
        }
    }

    free(nombreLocal);
}

t_mutex* buscarMutex(char* nombre) {
    for(int i = 0; i < list_size(scheduler->listaMutex); i++){
        t_mutex* mutex = list_get(scheduler->listaMutex, i);
        if(strcmp(mutex->nombre, nombre) == 0) return mutex;
    }
    return NULL;
}