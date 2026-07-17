#ifndef MAIN_H_
#define MAIN_H_
#include <commons/collections/queue.h>
#include <stdint.h>
#include <utils/utils.h>
#include <time.h>

#include <stdbool.h>

#define PRIORIDAD_MAXIMA 0

// Cola de procesos listos para ejecutar en CPU
extern pthread_mutex_t mutexDispatcher;
extern pthread_mutex_t mutexCpuId;
extern pthread_mutex_t mutexIOId;
extern pthread_mutex_t mutexModulosIO;
extern pthread_mutex_t mutexCpusEjecutando;
extern pthread_mutex_t mutexCompactacion;
extern pthread_mutex_t mutexListaPcbs;
extern pthread_mutex_t mutexSocketKM;

extern pthread_cond_t condDispatcher;

extern pthread_t hiloDispatcher;

extern bool compactando;
extern int cpusPendientesDesalojo;
extern t_list* listaPcbs;
extern t_queue* cpuLibres;
extern int socketKernelMemory;
extern int socketNotifKernelMemory;
extern t_list* cpusEjecutando;
extern t_list* listaIO;
extern char* algoritmoActual;
extern int rrQuantum;
extern int suspensionTimeout;
extern t_list* listaMemPendientes;
extern pthread_mutex_t mutexMemPendientes;



typedef enum{
    NEW, READY,EXEC, BLOCK, SUSPBLOCK, SUSPREADY, EXIT 
} estadoProceso;

typedef struct {
    uint32_t pid;
    estadoProceso estado;
    char* scriptPath; //instrucciones a ejecutar
    int prioridad;
    int prioridadTemporal;  // -1 si no tiene herencia activa
    char* blockedBy; // porque esta bloqueado "SLEEP", "STDIN", "STDOUT", nombre del mutex "MUTEX_1", NULL si no está bloqueado
    t_list* mutexHolding; // nombres (char*) de los mutex que tiene tomados
    uint32_t dirLogica; //direccion para kernelMemory
    time_t tiempoSuspension; // momento en que entro a SUSPBLOCK, para ordenar la des-suspension
    int generacionBloqueo; // se incrementa cada vez que entra a BLOCK, para que
                            // un timerSuspension de un bloqueo viejo (ya resuelto)
                            // no confunda un bloqueo nuevo con el que lo lanzó
} t_pcb;

// typedef struct {
//     t_queue* newQueue;
//     t_queue* readyQueue;   // FIFO o RR en CP2
//     t_queue* blockQueue;   // esperando IO
//     t_list*  listaMutex;    // lista de t_mutex*
//     t_list*  modulosIO;    // modulosIO conectados
//     int      nextPid;      // contador para asignar PIDs
// } t_scheduler;

typedef struct { // Necesitamos manejar varias colas, generamos un array de punteros, nos manejamos usando aritmetica de punteros???
    t_queue*  newQueue;
    t_queue** readyQueues;    // array de colas, una por prioridad
    int cantColas;      // cuántas colas hay (1 para FIFO/RR, N para CMN)
    char** algoritmoColas; // ["FIFO", "RR", "RR", "FIFO"]
    bool desalojo;
    t_queue*  blockQueue;
    t_list*   listaMutex;
    t_list*   modulosIO;
    int       nextPid;
} t_scheduler;

extern t_scheduler* scheduler;

typedef struct {
    uint32_t id;
    int socket;
    t_op_code tipo;      // "SLEEP", "STDIN", "STDOUT"
    t_queue* cola;   // procesos esperando este módulo
    bool ocupado;
    t_pcb* pcbEnCurso; // proceso que el módulo está atendiendo ahora mismo, NULL si ninguno (ver manejarConexionIO)
} t_modulo_io;

typedef struct {
    t_pcb*   pcb;
    uint32_t tamanio;  // para STDIN/STDOUT
    uint32_t tiempo;   // para SLEEP
} t_pedido_io;

typedef struct {
    uint32_t pid;
    int socketCpu;
} t_args_timer;

typedef struct {
    char*    nombre;
    uint32_t ownerPid;   // PID que lo tiene tomado, -1 si libre
    t_list* colaEspera; // procesos esperando este mutex
} t_mutex;

typedef struct {
    int socket;
    t_pcb* pcb;
} t_cpu_ejecutando;

// Un MEM_ALLOC que quedó bloqueado por fragmentación (Kernel Memory respondió
// RESP_PENDIENTE): guarda lo necesario para poder reintentar el mismo pedido
// más adelante, cuando llegue el aviso de que hay memoria nueva.
// Deliberadamente NO es SUSP_READY: ese estado es para procesos que ya fueron
// suspendidos de verdad (segmentos movidos a SWAP); acá el proceso nunca tocó
// el SWAP, solo le falta crear UN segmento nuevo que no entraba.
typedef struct {
    t_pcb* pcb;
    int idSegmento;
    uint32_t tamanio;
} t_pedido_mem_pendiente;


t_pcb* crearPcb(int pid, char* scriptPath, int priority);
t_pcb* buscarPcb(uint32_t pid);

t_modulo_io* buscarModulo(t_op_code tipo);
void admitirProceso(t_scheduler* scheduler, t_pcb* pcb);
void inicializarScheduler(bool conDesalojo, int cantColas, char** algoritmoColas);
void manejarInitProc(int sockerCliente);
void* manejarCliente(void* arg);
void* timerQuantum(void* arg);
void* manejarConexionCpu(int socketCliente);
void* manejarConexionIO(int socketCliente);
void* dispatcher(void* arg);
void encolarCpu(int socketCliente);
void manejarDesalojo(int socketCliente);
void manejarSyscallIO(int socketCliente);
bool manejarSyscallMutex(int socketCliente);
void manejarSyscallMem(int socketCliente, t_op_code tipo);
void manejarMemAllocPendiente(int socketCliente);
void manejarFinIO(int socketIO);
t_modulo_io* buscarModuloPorSocket(int socketIO);
void crearMutex(char* nombre);
bool lockMutex(t_pcb* pcb, char* nombre);
void unlockMutex(t_pcb* pcb, char* nombre);
t_mutex* buscarMutex(char* nombre);
bool todasLasColasVacias();
void encolarEnReady(t_pcb* pcb);

#endif