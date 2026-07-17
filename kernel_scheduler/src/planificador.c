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

static t_list* timersPendientes;
static pthread_mutex_t mutexTimers = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  condTimers  = PTHREAD_COND_INITIALIZER;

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
    timersPendientes = list_create();
}

t_pcb* crearPcb(int pid, char* scriptPath, int priority) {
    t_pcb* pcb = malloc(sizeof(t_pcb));
    pcb->pid               = pid;
    pcb->estado            = NEW;
    pcb->scriptPath        = strdup(scriptPath);
    pcb->prioridad         = priority;
    pcb->prioridadTemporal = -1;
    pcb->blockedBy         = NULL;
    pcb->mutexHolding      = list_create();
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
                send(cpuExec->socket, &cpuExec->pcb->pid, sizeof(uint32_t), MSG_NOSIGNAL);
                send(cpuExec->socket, &motivo, sizeof(uint32_t), MSG_NOSIGNAL);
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

        // Mandar PID a la CPU
        enviar_operacion(*socketCpu, SCHED_DESPACHAR_PROCESO);
        if (send(*socketCpu, &pcb->pid, sizeof(uint32_t), MSG_NOSIGNAL) != sizeof(uint32_t)) {
            log_error(logger, "## (%d) No se pudo despachar: la CPU se desconecto antes del envio", pcb->pid);
            free(socketCpu);
            encolarAlPrincipioDeReady(pcb);
            continue;
        }

        // Cambiar estado a EXEC
        pcb->estado = EXEC;
        log_info(logger, "## (%i) Pasa del estado READY al estado EXEC", pcb->pid);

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

        free(socketCpu);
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
        send(socketCpu, &pid, sizeof(uint32_t), MSG_NOSIGNAL);
        send(socketCpu, &motivo, sizeof(uint32_t), MSG_NOSIGNAL);
    }

    pthread_mutex_unlock(&mutexCpusEjecutando);
    return NULL;
}

// Un hilo unico (timerManager) atiende todos los timers de suspension desde
// una cola de vencimientos, en vez de un pthread por bloqueo.
typedef struct {
    uint32_t pid;
    int generacionEsperada;
    struct timespec vencimiento;
} t_timerPendiente;

static void sumarMillis(struct timespec* ts, int millis) {
    ts->tv_sec  += millis / 1000;
    ts->tv_nsec += (long)(millis % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_nsec -= 1000000000L;
        ts->tv_sec  += 1;
    }
}

static int compararTimespec(struct timespec* a, struct timespec* b) {
    if (a->tv_sec  != b->tv_sec)  return (a->tv_sec  < b->tv_sec)  ? -1 : 1;
    if (a->tv_nsec != b->tv_nsec) return (a->tv_nsec < b->tv_nsec) ? -1 : 1;
    return 0;
}

static int buscarIndiceMasProximo() {
    int indice = 0;
    t_timerPendiente* menor = list_get(timersPendientes, 0);
    for (int i = 1; i < list_size(timersPendientes); i++) {
        t_timerPendiente* candidato = list_get(timersPendientes, i);
        if (compararTimespec(&candidato->vencimiento, &menor->vencimiento) < 0) {
            menor = candidato;
            indice = i;
        }
    }
    return indice;
}

static void procesarVencimientoTimer(uint32_t pid, int generacionEsperada) {
    pthread_mutex_lock(&mutexListaPcbs);

    t_pcb* pcb = NULL;
    for (int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* candidato = list_get(listaPcbs, i);
        if (candidato->pid == pid) {
            pcb = candidato;
            break;
        }
    }

    bool hayQueSuspender = (pcb != NULL && pcb->estado == BLOCK
                             && pcb->generacionBloqueo == generacionEsperada);
    if (hayQueSuspender) {
        pcb->estado = SUSPBLOCK;
        pcb->tiempoSuspension = time(NULL);
        log_info(logger, "## (%d) Pasa del estado BLOCK al estado SUSPBLOCK", pid);
    }

    pthread_mutex_unlock(&mutexListaPcbs);

    if (hayQueSuspender) {
        avisarSuspensionAKM(pid);
    }
}

void* timerManager(void* arg) {
    (void)arg;

    while (1) {
        pthread_mutex_lock(&mutexTimers);

        while (list_is_empty(timersPendientes)) {
            pthread_cond_wait(&condTimers, &mutexTimers);
        }

        int indice = buscarIndiceMasProximo();
        struct timespec vencimiento = ((t_timerPendiente*)list_get(timersPendientes, indice))->vencimiento;

        // No confiamos en el puntero de arriba tras el wait: pudo cancelarse
        // y liberarse mientras esperabamos. Revisamos todo contra el reloj real.
        pthread_cond_timedwait(&condTimers, &mutexTimers, &vencimiento);

        struct timespec ahora;
        clock_gettime(CLOCK_REALTIME, &ahora);

        t_list* vencidos = list_create();
        int i = 0;
        while (i < list_size(timersPendientes)) {
            t_timerPendiente* t = list_get(timersPendientes, i);
            if (compararTimespec(&t->vencimiento, &ahora) <= 0) {
                list_remove(timersPendientes, i);
                list_add(vencidos, t);
            } else {
                i++;
            }
        }

        pthread_mutex_unlock(&mutexTimers);

        for (int j = 0; j < list_size(vencidos); j++) {
            t_timerPendiente* t = list_get(vencidos, j);
            procesarVencimientoTimer(t->pid, t->generacionEsperada);
            free(t);
        }
        list_destroy(vencidos);
    }
    return NULL;
}

void lanzarTimerSuspension(uint32_t pid, int generacionBloqueo) {
    t_timerPendiente* nuevo = malloc(sizeof(t_timerPendiente));
    nuevo->pid = pid;
    nuevo->generacionEsperada = generacionBloqueo;
    clock_gettime(CLOCK_REALTIME, &nuevo->vencimiento);
    sumarMillis(&nuevo->vencimiento, suspensionTimeout);

    pthread_mutex_lock(&mutexTimers);
    list_add(timersPendientes, nuevo);
    pthread_cond_signal(&condTimers); // por si este vence antes que el que se estaba esperando
    pthread_mutex_unlock(&mutexTimers);
}

// Saca de la cola el timer pendiente de un pid, si lo hay (bloqueo resuelto
// antes de tiempo).
void cancelarTimerSuspension(uint32_t pid) {
    pthread_mutex_lock(&mutexTimers);
    for (int i = 0; i < list_size(timersPendientes); i++) {
        t_timerPendiente* t = list_get(timersPendientes, i);
        if (t->pid == pid) {
            list_remove(timersPendientes, i);
            free(t);
            break;
        }
    }
    pthread_cond_signal(&condTimers); // por si el manager estaba esperando justo a este
    pthread_mutex_unlock(&mutexTimers);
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