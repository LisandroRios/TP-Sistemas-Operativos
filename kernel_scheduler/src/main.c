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

// --------- VARIABLES GLOBALES ------------

t_scheduler* scheduler = NULL;
t_queue* cpuLibres = NULL;
t_list* cpusEjecutando = NULL;
char* scriptPathInicial = NULL;
char** algoritmoColas = NULL;
int cantColas = 0;   
pthread_mutex_t mutexDispatcher = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexModulosIO = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexCpuId = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexIOId = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  condDispatcher = PTHREAD_COND_INITIALIZER;
pthread_mutex_t mutexCpusEjecutando = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexCompactacion = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexListaPcbs = PTHREAD_MUTEX_INITIALIZER;
bool compactando = false;
int cpusPendientesDesalojo = 0;
int socketKernelMemory = -1;
int socketNotifKernelMemory = -1;
pthread_mutex_t mutexSocketKM = PTHREAD_MUTEX_INITIALIZER;
char* algoritmoActual;
int rrQuantum;
int suspensionTimeout;
t_list* listaIO = NULL;
t_list* listaPcbs = NULL;
t_list* listaMemPendientes = NULL;
pthread_mutex_t mutexMemPendientes = PTHREAD_MUTEX_INITIALIZER;
pthread_t hiloDispatcher;

void* manejarCliente(void* arg) {

    int socketCliente = *(int*)arg;
    free(arg);

    // Recibimos el handshake y respondemos HANDSHAKE_OK automaticamente
    int operacion = recibirHandshake(socketCliente, logger);

    switch (operacion) {
        case HANDSHAKE_CPU:
            manejarConexionCpu(socketCliente);
            break;
        case HANDSHAKE_IO:
            manejarConexionIO(socketCliente);            break;
        case -1:
            log_error(logger, "## Error en el handshake, cerrando conexion");
            close(socketCliente);
            break;
        default:
            log_warning(logger, "## Conexion desconocida (op=%d), cerrando", operacion);
            close(socketCliente);
            break;
    }
    return NULL;
}

// --------- MAIN ------------ 

int main(int argc, char* argv[]) {
    
    t_config* config = config_create(argv[1]);
    scriptPathInicial = argv[2]; 

    char* nivelLog               = config_get_string_value(config, "LOG_LEVEL");
    char* puertoEscucha          = config_get_string_value(config, "PUERTO_ESCUCHA");
    char* ipKernelMemory         = config_get_string_value(config, "IP_KERNEL_MEMORY");
    char* puertoKernelMemory     = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");
    algoritmoActual              = config_get_string_value(config, "PLANIFICATION_ALGORITHM");
    rrQuantum                    = config_get_int_value(config, "RR_QUANTUM");
    suspensionTimeout            = config_get_int_value(config, "SUSPENSION_TIMEOUT");
    char* conDesalojoStr         = config_get_string_value(config, "QUEUE_PREEMPTION");
    bool conDesalojo             = strcmp(conDesalojoStr, "TRUE") == 0;
    

    if(strcmp(algoritmoActual, "CMN") == 0) {
        algoritmoColas = config_get_array_value(config, "QUEUES_ALGORITHMS");
        
        while(algoritmoColas[cantColas] != NULL) {
            cantColas++;
        }
    } else {
        cantColas = 1;
        algoritmoColas = malloc(sizeof(char*) * 2);
        algoritmoColas[0] = algoritmoActual;
        algoritmoColas[1] = NULL;
    }

    logger = log_create("log.log", "ServidorScheduler", 1, log_level_from_string(nivelLog));

    // Conectar con Kernel Memory
    socketKernelMemory = crear_conexion(ipKernelMemory, puertoKernelMemory);
    if (socketKernelMemory < 0) {
        log_error(logger, "No se pudo conectar a Kernel Memory");
        return -1;
    }

    // Mandamos el handshake usando la funcion de utils
    if (realizarHandshake(socketKernelMemory, HANDSHAKE_KERNEL_SCHEDULER, logger) < 0) {
        log_error(logger, "Fallo el handshake con Kernel Memory");
        close(socketKernelMemory);
        return -1;
    }
    log_info(logger, "## Conectado a Kernel Memory");

    // Segunda conexión dedicada a notificaciones asincrónicas de Kernel Memory
    // (compactación, memoria corrupta), separada del socket de pedidos síncronos.
    socketNotifKernelMemory = crear_conexion(ipKernelMemory, puertoKernelMemory);
    if (socketNotifKernelMemory < 0) {
        log_error(logger, "No se pudo abrir el socket de notificaciones con Kernel Memory");
        return -1;
    }
    if (realizarHandshake(socketNotifKernelMemory, HANDSHAKE_KERNEL_SCHEDULER_NOTIF, logger) < 0) {
        log_error(logger, "Fallo el handshake del socket de notificaciones con Kernel Memory");
        close(socketNotifKernelMemory);
        return -1;
    }
    log_info(logger, "## Conectado a Kernel Memory (canal de notificaciones)");

    // Levantar el servidor para CPUs e IO
    int socketServidor = iniciar_servidor(puertoEscucha);
    if (socketServidor < 0) {
        log_error(logger, "No se pudo iniciar el servidor");
        return -1;
    }
    log_info(logger, "Servidor listo para recibir conexiones");

    t_args_servidor* args = malloc(sizeof(t_args_servidor));
    args->socket_servidor = socketServidor;
    args->handler = manejarCliente;

    inicializarScheduler(conDesalojo, cantColas, algoritmoColas); 

    // Creamos proceso principal
    t_pcb* procesoPrincipal = crearPcb(0, scriptPathInicial, PRIORIDAD_MAXIMA);
    scheduler -> nextPid = 1;
    // Notificar a Kernel Memory para que registre el proceso 0
    pthread_mutex_lock(&mutexSocketKM);
    enviar_operacion(socketKernelMemory, SCHED_CREAR_PROCESO);
    send(socketKernelMemory, &procesoPrincipal->pid, sizeof(uint32_t), 0);
    enviar_string(socketKernelMemory, scriptPathInicial);
    // Esperar confirmación de KM
    t_op_code resp_km;
    recv(socketKernelMemory, &resp_km, sizeof(t_op_code), MSG_WAITALL);
    pthread_mutex_unlock(&mutexSocketKM);
    if (resp_km != RESP_OK) {
        log_error(logger, "## KM no pudo crear el proceso 0 (resp: %d)", resp_km);
        return -1;
    }

    admitirProceso(scheduler, procesoPrincipal);

    // Lanzamos el hilo que escucha mensajes de Kernel Memory DESPUÉS del handshake inicial
    pthread_t hiloKM;
    pthread_create(&hiloKM, NULL, escucharKernelMemory, NULL);
    pthread_detach(hiloKM);

    // Lanzamos el hilo del dispatcher
    pthread_create(&hiloDispatcher, NULL, dispatcher, NULL);
    pthread_detach(hiloDispatcher);

    // Lanzamos el hilo unico que administra todos los timers de suspension
    pthread_t hiloTimerManager;
    pthread_create(&hiloTimerManager, NULL, timerManager, NULL);
    pthread_detach(hiloTimerManager);

    // Lanzamos el servidor multihilo
    pthread_t hiloServidor;
    pthread_create(&hiloServidor, NULL, atenderConexiones, args);
    pthread_join(hiloServidor, NULL); // queda bloqueado esperando conexiones

    config_destroy(config);
    return 0;
}
