#ifndef MAIN_H_
#define MAIN_H_
#include <commons/collections/queue.h>
#include <stdint.h>
#include <utils/utils.h>

#define PRIORIDAD_MAXIMA 0

extern t_queue* cpuLibres; // Cola de procesos listos para ejecutar en CPU

extern pthread_mutex_t mutexDispatcher;
extern pthread_mutex_t mutexCpuId;
extern pthread_cond_t condDispatcher;

typedef enum{
    NEW, READY,EXEC, BLOCK, SUSPBLOCK, SUSPREADY, EXIT 
} estadoProceso;


typedef struct {
    uint32_t pid;
    estadoProceso estado;
    char* scriptPath; //instrucciones a ejecutar
    int prioridad;
    int remainingQuantum;
    char* blockedBy; // porque esta bloqueado "SLEEP", "STDIN", "STDOUT", nombre del mutex "MUTEX_1", NULL si no está bloqueado
    char* mutexHolding; // mutex que tiene tomado, NULL si no tiene ninguno
} t_pcb;

typedef struct {
    t_queue* newQueue;
    t_queue* readyQueue;   // FIFO o RR en CP2
    t_queue* blockQueue;   // esperando IO
    t_list*  mutexList;    // lista de t_mutex*

    int      nextPid;      // contador para asignar PIDs
} t_scheduler;

extern t_scheduler* scheduler;

/*
typedef struct {
    char*    name;
    uint32_t ownerPID;     // PID que lo tiene tomado, -1 si libre
    t_queue* waitingQueue; // procesos esperando este mutex
} t_mutex;
*/


t_pcb* crearPcb(int pid, char* scriptPath, int priority);
void admitirProceso(t_scheduler* scheduler, t_pcb* pcb);
void inicializarScheduler();
void manejarInitProc(char* scriptPath, int priority);
void* manejarCliente(void* arg);
void* timerQuantum(void* arg);
void* manejarConexionCpu(int socketCliente);

#endif