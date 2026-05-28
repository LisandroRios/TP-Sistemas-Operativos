#include "semaforos.h"
#include <stdlib.h>
#include <string.h>

void crearMutex(char* nombre) {
    t_mutex* mutex      = malloc(sizeof(t_mutex));
    mutex->nombre       = strdup(nombre);
    mutex->ownerPid     = -1;
    mutex->colaEspera   = queue_create();

    list_add(scheduler->listaMutex, mutex);
    log_info(logger, "## Mutex %s creado", nombre);
}

void lockMutex(t_pcb* pcb, char* nombre) {

    t_mutex* mutex = buscarMutex(nombre);

    if(mutex->ownerPid == -1) {
        // mutex libre, lo tomamos
        mutex->ownerPid = pcb->pid;
        pcb->mutexHolding = strdup(nombre);
        log_info(logger, "## (%d) Toma el Mutex %s", pcb->pid, nombre);
    } else {
        // mutex ocupado, el proceso pasa a BLOCK
        pcb->estado = BLOCK;
        pcb->blockedBy = strdup(nombre);
        log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pcb->pid);
        queue_push(mutex->colaEspera, pcb);
    }
}

void unlockMutex(t_pcb* pcb, char* nombre) {

    t_mutex* mutex = buscarMutex(nombre);

    log_info(logger, "## (%d) Libera el Mutex %s", pcb->pid, nombre);
    
    mutex->ownerPid = -1;
    free(pcb->mutexHolding);
    pcb->mutexHolding = NULL;

    if(!queue_is_empty(mutex->colaEspera)) {
        t_pcb* siguiente = queue_pop(mutex->colaEspera);
        mutex->ownerPid = siguiente->pid;
        siguiente->mutexHolding = strdup(nombre);
        siguiente->blockedBy = NULL;
        
        log_info(logger, "## (%d) Toma el Mutex %s", siguiente->pid, nombre);
        log_info(logger, "## (%d) Pasa del estado BLOCK al estado READY", siguiente->pid);
        
        encolarEnReady(siguiente);
    }
}

t_mutex* buscarMutex(char* nombre) {
    for(int i = 0; i < list_size(scheduler->listaMutex); i++){
        t_mutex* mutex = list_get(scheduler->listaMutex, i);
        if(strcmp(mutex->nombre, nombre) == 0) return mutex;
    }
    return NULL;
}