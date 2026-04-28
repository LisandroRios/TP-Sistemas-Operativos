#include <utils/utils.h>
#include <main.h>

t_scheduler* scheduler = NULL;
t_queue* cpuLibres = NULL;
char* scriptPathInicial = NULL;
pthread_mutex_t mutexDispatcher = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexCpuId = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  condDispatcher = PTHREAD_COND_INITIALIZER;

int main(int argc, char* argv[]) {
    
    logger = log_create("log.log", "ServidorScheduler", 1, LOG_LEVEL_DEBUG);

    t_config* config = config_create(argv[1]);
    scriptPathInicial = argv[2]; 

    char* puertoEscucha          = config_get_string_value(config, "PUERTO_ESCUCHA");
    char* ipKernelMemory         = config_get_string_value(config, "IP_KERNEL_MEMORY");
    char* puertoKernelMemory     = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");

    // Conectar con Kernel Memory
    int socketKernelMemory = crear_conexion(ipKernelMemory, puertoKernelMemory);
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

    pthread_t hiloServidor;
    pthread_create(&hiloServidor, NULL, atenderConexiones, args);
    pthread_detach(hiloServidor);

    inicializarScheduler(); 

    // Creamos proceso principal
    t_pcb* procesoPrincipal = crearPcb(0, scriptPathInicial, PRIORIDAD_MAXIMA);
    admitirProceso(scheduler, procesoPrincipal); 


    config_destroy(config);
    return 0;
}

/*
void manejarInitProc(char* scriptPath, int priority) {
    t_pcb* nuevoPcb = crearPcb(scheduler->nextPid++, scriptPath, priority);
    kernel_memory_crear_proceso(nuevoPcb->pid, scriptPath); // avisa a KM
    admitirProceso(scheduler, nuevoPcb);
}
*/

t_pcb* crearPcb(int pid, char* scriptPath, int priority) {
    t_pcb* pcb = malloc(sizeof(t_pcb));
    pcb->pid              = pid;
    pcb->estado           = NEW;
    pcb->scriptPath       = strdup(scriptPath);
    pcb->prioridad        = priority;
    pcb->remainingQuantum = 0;
    pcb->blockedBy        = NULL;
    pcb->mutexHolding     = NULL;
    
    log_info(logger, "## (%i) Se crea el proceso - Estado: NEW", pid);
    return pcb;
}

void admitirProceso(t_scheduler* scheduler, t_pcb* pcb) {

    // Pasa inmediatamente a READY (sin ninguna limitación)
    pcb->estado = READY;
    pthread_mutex_lock(&mutexDispatcher);
    queue_push(scheduler->readyQueue, pcb);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
    log_info(logger, "## (%i) Pasa del estado NEW al estado READY", pcb->pid);
}

void inicializarScheduler() {
    scheduler = malloc(sizeof(t_scheduler));
    scheduler->newQueue    = queue_create();
    scheduler->readyQueue  = queue_create();
    scheduler->blockQueue  = queue_create();
    scheduler->mutexList   = list_create();
    scheduler->nextPid     = 0;
    cpuLibres = queue_create();
}

void* manejarCliente(void* arg) {

    int socketCliente = *(int*)arg;
    free(arg);

    // Recibimos el handshake y respondemos HANDSHAKE_OK automaticamente
    int operacion = recibirHandshake(socketCliente, logger);

    switch (operacion) {
        case HANDSHAKE_CPU:

            static uint32_t cpuId = 0;
            pthread_mutex_lock(&mutexCpuId);
            uint32_t miId = cpuId++;
            pthread_mutex_unlock(&mutexCpuId);

            send(socketCliente, &miId, sizeof(uint32_t), 0);
            log_info(logger, "## CPU %i Conectada", miId);

            uint32_t* socketCpu = malloc(sizeof(uint32_t)); // Guardamos el socket de la CPU como libre
            *socketCpu = socketCliente;

            pthread_mutex_lock(&mutexDispatcher);
            queue_push(cpuLibres, socketCpu);
            pthread_cond_signal(&condDispatcher);
            pthread_mutex_unlock(&mutexDispatcher);
/*
            while((op = recibir_operacion(socketCliente)) != -1) {
                switch(op) {
                    case CPU_PROCESO_DESALOJADO:
                        manejarDesalojo(socketCliente, ...);
                        break;
                    case CPU_SYSCALL_IO:
                        manejarSyscallIO(socketCliente, ...);
                        break;
                    case CPU_SYSCALL_MUTEX:
                        manejarSyscallMutex(socketCliente, ...);
                        break;
                    }
                }
*/
            break;
        case HANDSHAKE_IO:
            log_info(logger, "## Modulo IO conectado");
            break;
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

void* dispatcher(void* arg) {
    while(1) {
        
        pthread_mutex_lock(&mutexDispatcher);

        while(queue_is_empty(scheduler->readyQueue) || queue_is_empty(cpuLibres)) {
            pthread_cond_wait(&condDispatcher, &mutexDispatcher);
        }
        uint32_t* socketCpu = queue_pop(cpuLibres);
        t_pcb* pcb = queue_pop(scheduler->readyQueue);
        
        pthread_mutex_unlock(&mutexDispatcher);

        // Cambiar estado a EXEC
        pcb->estado = EXEC;
        log_info(logger, "## (%i) Pasa del estado READY al estado EXEC", pcb->pid);
        
        // Mandar PID a la CPU
        enviar_operacion(*socketCpu, SCHED_DESPACHAR_PROCESO);
        send(*socketCpu, &pcb->pid, sizeof(uint32_t), 0);
        
        free(socketCpu);
    }
    return NULL;
}