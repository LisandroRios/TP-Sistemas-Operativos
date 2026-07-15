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

void inicializarScheduler(bool conDesalojo, int cantColas, char** algoritmoColas) {
    scheduler = malloc(sizeof(t_scheduler));
    scheduler->newQueue = queue_create(); 
    scheduler->blockQueue = queue_create();
    scheduler->listaMutex = list_create();
    scheduler->nextPid = 0;
    scheduler->cantColas = cantColas;
    scheduler->algoritmoColas = algoritmoColas;
    scheduler->desalojo = conDesalojo;

    scheduler->readyQueues = malloc(sizeof(t_queue*) * cantColas);
    for(int i = 0; i < cantColas; i++) {
        scheduler->readyQueues[i] = queue_create();
    }

    cpuLibres = queue_create();
    listaPcbs = list_create();
    listaIO = list_create();
    cpusEjecutando = list_create();
    listaMemPendientes = list_create();
}

t_pcb* crearPcb(int pid, char* scriptPath, int priority) {
    t_pcb* pcb = malloc(sizeof(t_pcb));
    pcb->pid               = pid;
    pcb->estado            = NEW;
    pcb->scriptPath        = strdup(scriptPath);
    pcb->prioridad         = priority;
    pcb->prioridadTemporal = -1;
    pcb->blockedBy         = NULL;
    pcb->mutexHolding      = NULL;
    pcb->dirLogica         = 0;
    pcb->tiempoSuspension  = 0;
    pcb->generacionBloqueo = 0;

    pthread_mutex_lock(&mutexListaPcbs);
    list_add(listaPcbs, pcb);
    pthread_mutex_unlock(&mutexListaPcbs);
    
    log_info(logger, "## (%i) Se crea el proceso - Estado: NEW", pid);
    return pcb;
}

// Prioridad "real" a efectos de scheduling: la heredada si hay una activa,
// sino la de base. Ver comentario en planificador.h.
int prioridadEfectiva(t_pcb* pcb) {
    return (pcb->prioridadTemporal != -1) ? pcb->prioridadTemporal : pcb->prioridad;
}

void encolarEnReady(t_pcb* pcb) {
    pcb->estado = READY;

    int prioridad = prioridadEfectiva(pcb);

    pthread_mutex_lock(&mutexDispatcher);
    queue_push(scheduler->readyQueues[prioridad], pcb);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);

    log_info(logger, "## (%d) Pasa a estado READY", pcb->pid);

    if(scheduler->desalojo && strcmp(algoritmoActual, "CMN") == 0) {
        pthread_mutex_lock(&mutexCpusEjecutando);
        for(int i = 0; i < list_size(cpusEjecutando); i++) {
            t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
            int prioridadEjecutando = prioridadEfectiva(cpuExec->pcb);

            if(prioridadEjecutando > prioridad) {
                log_info(logger, "## (%d) Prioridad: %d - Desalojado por cola más prioritaria por el proceso %d con prioridad %d",
                    cpuExec->pcb->pid,
                    prioridadEjecutando,
                    pcb->pid,
                    prioridad);

                uint32_t motivo = MOTIVO_PRIORIDAD;
                enviar_operacion(cpuExec->socket, SCHED_INTERRUPCION_CPU);
                send(cpuExec->socket, &cpuExec->pcb->pid, sizeof(uint32_t), 0);
                send(cpuExec->socket, &motivo, sizeof(uint32_t), 0);
                break;
            }
        }
        pthread_mutex_unlock(&mutexCpusEjecutando);
    }
}

void encolarAlPrincipioDeReady(t_pcb* pcb) {
    pcb->estado = READY;

    int prioridad = prioridadEfectiva(pcb);

    pthread_mutex_lock(&mutexDispatcher);

    t_queue* colaOriginal = scheduler->readyQueues[prioridad];
    t_queue* colaTemp = queue_create();

    queue_push(colaTemp, pcb); // el nuevo va primero

    while(!queue_is_empty(colaOriginal)) {
        queue_push(colaTemp, queue_pop(colaOriginal));
    }

    queue_destroy(colaOriginal);
    scheduler->readyQueues[prioridad] = colaTemp;

    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
}

void admitirProceso(t_scheduler* scheduler, t_pcb* pcb) {
    if(pcb->prioridad >= scheduler->cantColas) {
        log_error(logger, "## (%d) Prioridad %d fuera de rango", pcb->pid, pcb->prioridad);
        return;
    }
    
    log_info(logger, "## (%i) Pasa del estado NEW al estado READY", pcb->pid);
    encolarEnReady(pcb); // <-- Reemplaza toda la lógica repetida
}

bool todasLasColasVacias() {
    for(int i = 0; i < scheduler->cantColas; i++) {
        if(!queue_is_empty(scheduler->readyQueues[i])) return false;
    }
    return true;
}

void* dispatcher(void* arg) {
    while(1) {
        
        pthread_mutex_lock(&mutexDispatcher);

        while(queue_is_empty(cpuLibres) || todasLasColasVacias() || compactando) {
            pthread_cond_wait(&condDispatcher, &mutexDispatcher);
        }

        int colaElegida = -1;
        for(int i = 0; i < scheduler->cantColas; i++) {
            if(!queue_is_empty(scheduler->readyQueues[i])) {
                colaElegida = i;
                break;
            }
        } 
         
        uint32_t* socketCpu = queue_pop(cpuLibres);
        t_pcb* pcb = queue_pop(scheduler->readyQueues[colaElegida]);
        
        pthread_mutex_unlock(&mutexDispatcher);

        // Cambiar estado a EXEC
        pcb->estado = EXEC;
        log_info(logger, "## (%i) Pasa del estado READY al estado EXEC", pcb->pid);
        
        // Mandar PID a la CPU
        enviar_operacion(*socketCpu, SCHED_DESPACHAR_PROCESO);
        send(*socketCpu, &pcb->pid, sizeof(uint32_t), 0);

        t_cpu_ejecutando* cpuExec = malloc(sizeof(t_cpu_ejecutando));
        cpuExec->socket = *socketCpu;
        cpuExec->pcb    = pcb;
        pthread_mutex_lock(&mutexCpusEjecutando);
        list_add(cpusEjecutando, cpuExec);
        pthread_mutex_unlock(&mutexCpusEjecutando); 

        if(strcmp(scheduler->algoritmoColas[colaElegida], "RR") == 0) {
            t_args_timer* args = malloc(sizeof(t_args_timer));
            args->pid = pcb->pid;
            args->socketCpu = *socketCpu;  // el socket de esa CPU específica
            
            pthread_t hiloTimer;
            pthread_create(&hiloTimer, NULL, timerQuantum, args);
            pthread_detach(hiloTimer);
        }
    }
    return NULL;
}


void* timerQuantum(void* arg) {
    t_args_timer* args = (t_args_timer*)arg;
    uint32_t pid = args->pid;
    int socketCpu = args->socketCpu;
    free(args);

    usleep(rrQuantum * 1000); 

// Verificar que el proceso sigue ejecutando en esa CPU antes de interrumpir
    pthread_mutex_lock(&mutexCpusEjecutando);
    bool sigueEjecutando = false;
    for(int i = 0; i < list_size(cpusEjecutando); i++) {
        t_cpu_ejecutando* cpuExec = list_get(cpusEjecutando, i);
        if(cpuExec->socket == socketCpu && cpuExec->pcb->pid == pid) {
            sigueEjecutando = true;
            break;
        }
    }
    if(sigueEjecutando) {
        uint32_t motivo = MOTIVO_FIN_QUANTUM;
        enviar_operacion(socketCpu, SCHED_INTERRUPCION_CPU);
        send(socketCpu, &pid, sizeof(uint32_t), 0);
        send(socketCpu, &motivo, sizeof(uint32_t), 0);
    }

    pthread_mutex_unlock(&mutexCpusEjecutando);
    return NULL;
}

// Un proceso puede bloquearse mas de una vez en su vida (SLEEP, despues
// MEM_ALLOC pendiente, despues un mutex ocupado, etc). Cada bloqueo lanza su
// propio timer, pero si un bloqueo termina ANTES de que se cumpla el
// suspensionTimeout, el timer de ESE bloqueo sigue vivo en segundo plano -no
// hay forma de cancelarlo- y puede despertarse cuando el proceso ya esta en
// otro bloqueo completamente distinto. Sin nada mas, el timer viejo solo
// miraba "pcb->estado == BLOCK" y confundia el bloqueo nuevo con el viejo,
// suspendiendo al proceso por un motivo que no corresponde.
// generacionEsperada es la "foto" del contador pcb->generacionBloqueo tomada
// en el momento en que se lanzo ESTE timer puntual: si al despertar el
// contador ya cambio (hubo un bloqueo nuevo en el medio), el timer sabe que
// es viejo y no hace nada.
typedef struct {
    uint32_t pid;
    int generacionEsperada;
} t_argsTimerSuspension;

static void* timerSuspension(void* arg) {
    t_argsTimerSuspension* args = (t_argsTimerSuspension*)arg;
    uint32_t pid = args->pid;
    int generacionEsperada = args->generacionEsperada;
    free(args);

    usleep(suspensionTimeout * 1000);

    // Buscamos el pcb a mano bajo el lock para poder chequear y mutar el
    // estado atomicamente (buscarPcb toma y suelta el mutex por su cuenta,
    // dejaria una ventana entre buscar y decidir).
    pthread_mutex_lock(&mutexListaPcbs);

    t_pcb* pcb = NULL;
    for(int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* candidato = list_get(listaPcbs, i);
        if(candidato->pid == pid) {
            pcb = candidato;
            break;
        }
    }

    bool hayQueSuspender = (pcb != NULL && pcb->estado == BLOCK
                             && pcb->generacionBloqueo == generacionEsperada);
    if(hayQueSuspender) {
        pcb->estado = SUSPBLOCK;
        pcb->tiempoSuspension = time(NULL);
        log_info(logger, "## (%d) Pasa del estado BLOCK al estado SUSPBLOCK", pid);
    }

    pthread_mutex_unlock(&mutexListaPcbs);

    // El aviso a Kernel Memory (I/O de red) va fuera del lock.
    if(hayQueSuspender) {
        avisarSuspensionAKM(pid);
    }

    return NULL;
}

void lanzarTimerSuspension(uint32_t pid, int generacionBloqueo) {
    t_argsTimerSuspension* args = malloc(sizeof(t_argsTimerSuspension));
    args->pid = pid;
    args->generacionEsperada = generacionBloqueo;

    pthread_t hiloTimer;
    pthread_create(&hiloTimer, NULL, timerSuspension, args);
    pthread_detach(hiloTimer);
}

t_pcb* buscarPcb(uint32_t pid) {
    pthread_mutex_lock(&mutexListaPcbs);
    t_pcb* resultado = NULL;
    for(int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* pcb = list_get(listaPcbs, i);
        if(pcb->pid == pid) {
            resultado = pcb;
            break;
        }
    }
    pthread_mutex_unlock(&mutexListaPcbs);
    return resultado;
}

void eliminarPcb(uint32_t pid) {
    pthread_mutex_lock(&mutexListaPcbs);
    for(int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* pcb = list_get(listaPcbs, i);
        if(pcb->pid == pid) {
            list_remove(listaPcbs, i);
            break;
        }
    }
    pthread_mutex_unlock(&mutexListaPcbs);
}