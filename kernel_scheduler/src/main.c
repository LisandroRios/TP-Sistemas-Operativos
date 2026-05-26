#include <utils/utils.h>
#include <main.h>

// --------- VARIABLES GLOBALES ------------

t_scheduler* scheduler = NULL;
t_queue* cpuLibres = NULL;
char* scriptPathInicial = NULL;
char** algoritmoColas = NULL;
int cantColas = 0;   
pthread_mutex_t mutexDispatcher = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexModulosIO = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexCpuId = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutexIOId = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  condDispatcher = PTHREAD_COND_INITIALIZER;
int socketKernelMemory = -1;
char* algoritmoActual;
int rrQuantum;
t_list* listaIO = NULL;
t_list* listaPcbs = NULL;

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
    char* conDesalojoStr = config_get_string_value(config, "QUEUE_PREEMPTION");
    bool conDesalojo = strcmp(conDesalojoStr, "TRUE") == 0;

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
    admitirProceso(scheduler, procesoPrincipal); 

    pthread_t hiloDispatcher;
    pthread_create(&hiloDispatcher, NULL, dispatcher, NULL);
    pthread_detach(hiloDispatcher);

    pthread_t hiloServidor;
    pthread_create(&hiloServidor, NULL, atenderConexiones, args);
    pthread_join(hiloServidor, NULL); // queda bloqueado esperando

    config_destroy(config);
    return 0;
}

// --------- FUNCIONES ------------ 

void manejarInitProc(int socketCliente) {
    uint32_t pidPadre;
    uint32_t prioridad;
    recv(socketCliente, &pidPadre, sizeof(uint32_t), MSG_WAITALL);
    char* scriptPath = recibir_string(socketCliente);
    recv(socketCliente, &prioridad, sizeof(uint32_t), MSG_WAITALL);
    //creamos proceso hijo
    t_pcb* nuevoPcb = crearPcb(scheduler->nextPid++, scriptPath, prioridad);

    //avisamos a kernelMemory
    enviar_operacion(socketKernelMemory, SCHED_CREAR_PROCESO);
    send(socketKernelMemory, &nuevoPcb->pid, sizeof(uint32_t), 0);
    enviar_string(socketKernelMemory, scriptPath);

    //admitimos el proceso nuevo
    admitirProceso(scheduler, nuevoPcb);

    free(scriptPath);
}

t_pcb* crearPcb(int pid, char* scriptPath, int priority) {
    t_pcb* pcb = malloc(sizeof(t_pcb));
    pcb->pid              = pid;
    pcb->estado           = NEW;
    pcb->scriptPath       = strdup(scriptPath);
    pcb->prioridad        = priority;
    pcb->blockedBy        = NULL;
    pcb->mutexHolding     = NULL;
    pcb->dirLogica        = 0;

    list_add(listaPcbs, pcb);
    
    log_info(logger, "## (%i) Se crea el proceso - Estado: NEW", pid);
    return pcb;
}

void admitirProceso(t_scheduler* scheduler, t_pcb* pcb) {

    if(pcb->prioridad >= scheduler->cantColas) {
        log_error(logger, "## (%d) Prioridad %d fuera de rango", pcb->pid, pcb->prioridad);
        return;
    } // Antes de ponerla en una cola debemos revisar si su nivel de prioridad esta contempla en las que debemos atender


    pcb->estado = READY;
    pthread_mutex_lock(&mutexDispatcher);
    queue_push(scheduler->readyQueues[pcb->prioridad], pcb);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
    log_info(logger, "## (%i) Pasa del estado NEW al estado READY", pcb->pid);
}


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
}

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
            manejarConexionIO(socketCliente);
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

void* manejarConexionCpu(int socketCliente) { // Recibe un file descriptor de la CPU que se conectó

    static uint32_t cpuId = 0;
    pthread_mutex_lock(&mutexCpuId);
    uint32_t miId = cpuId++;
    pthread_mutex_unlock(&mutexCpuId);

    send(socketCliente, &miId, sizeof(uint32_t), 0);
    log_info(logger, "## CPU %i Conectada", miId);

    encolarCpu(socketCliente);
    t_op_code op;
    
    while((op = recibir_operacion(socketCliente)) != -1) {
        switch(op) {
            case CPU_PROCESO_DESALOJADO:
                manejarDesalojo(socketCliente);
                break;
            case CPU_SYSCALL_IO:
                manejarSyscallIO(socketCliente);
                break;
            case CPU_SYSCALL_MUTEX:
                manejarSyscallMutex(socketCliente);
                break;
            case CPU_SYSCALL_INIT_PROC:
                manejarInitProc(socketCliente);
                break;
            default:
                log_error(logger,  "interrupcion desconocida");
        }

        encolarCpu(socketCliente);
    }

    log_warning(logger, "## CPU desconectada");
    return NULL;
}

void encolarCpu(int socketCliente) {

    int* punteroFdSocket = malloc(sizeof(int));
    *punteroFdSocket     = socketCliente; // para pasar puntero a queue_push y no un int

    pthread_mutex_lock(&mutexDispatcher);
    queue_push(cpuLibres, punteroFdSocket);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);
}

void* manejarConexionIO(int socketCliente) {

    t_op_code tipoIO;
    recv(socketCliente, &tipoIO, sizeof(t_op_code), MSG_WAITALL); //recibimos el tipo de IO
    log_info(logger, "## Modulo IO conectado");

    static uint32_t IOId = 0;
    pthread_mutex_lock(&mutexIOId);
    uint32_t miId = IOId++;
    pthread_mutex_unlock(&mutexIOId);

    //creamos el struct de IO y le asignamos los valores correspondientes
    t_modulo_io* moduloIO = malloc(sizeof(t_modulo_io));
    moduloIO->id      = miId;
    moduloIO->socket  = socketCliente;
    moduloIO->tipo    = tipoIO;
    moduloIO->cola    = queue_create();
    moduloIO->ocupado = false;

    pthread_mutex_lock(&mutexModulosIO); // Lo agregamos que sino falla todo 
    list_add(listaIO, moduloIO);
    pthread_mutex_unlock(&mutexModulosIO);


    //recibimos cuando un proceso termina su IO y lo mandamos a ready
    t_op_code codigoFinIo = IO_FIN_OPERACION;
    while(recv(socketCliente, &codigoFinIo, sizeof(t_op_code), MSG_WAITALL)){
        manejarFinIO(socketCliente);
    }

    return 0;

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

        while(queue_is_empty(cpuLibres) || todasLasColasVacias()) {
            pthread_cond_wait(&condDispatcher, &mutexDispatcher);
        }

        int colaElegida = -1;
        for(int i = 0; i < scheduler->cantColas; i++) {
            if(!queue_is_empty(scheduler->readyQueues[i])) {
                colaElegida = i;
                break;
            }
        } // Elijo aca, si lo hago antes capaz se enlista una cola, y ejecutamos mal las prioridades o planificamos dos veces. Capaz es menos eficiente(???).

         
        uint32_t* socketCpu = queue_pop(cpuLibres);
        t_pcb* pcb = queue_pop(scheduler->readyQueues[colaElegida]);
        
        pthread_mutex_unlock(&mutexDispatcher);

        // Cambiar estado a EXEC
        pcb->estado = EXEC;
        log_info(logger, "## (%i) Pasa del estado READY al estado EXEC", pcb->pid);
        
        // Mandar PID a la CPU
        enviar_operacion(*socketCpu, SCHED_DESPACHAR_PROCESO);
        send(*socketCpu, &pcb->pid, sizeof(uint32_t), 0);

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

    usleep(rrQuantum * 1000); // milisegs a microsegs

    // mandar interrupción a esa CPU
    enviar_operacion(socketCpu, SCHED_INTERRUPCION_CPU);
    send(socketCpu, &pid, sizeof(uint32_t), 0);

    return NULL;
}

void manejarDesalojo(int socketCliente) {
//recibo pid y motivo
    uint32_t pid;
    uint8_t motivo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &motivo, sizeof(uint8_t), MSG_WAITALL);

    t_pcb* pcb = buscarPcb(pid);

    switch(motivo) {
        case MOTIVO_FIN_QUANTUM:
            log_info(logger, "## (%d) - Desalojado por fin de quantum", pid);
            pcb->estado = READY;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado READY", pid);
            pthread_mutex_lock(&mutexDispatcher);
            queue_push(scheduler->readyQueues[pcb->prioridad], pcb);
            pthread_cond_signal(&condDispatcher);
            pthread_mutex_unlock(&mutexDispatcher);
            break;

        case MOTIVO_EXIT:
            pcb->estado = EXIT;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado EXIT", pid);
            log_info(logger, "## (%d) finalizó su ejecución con motivo de EXIT", pid);
            break;

        case MOTIVO_SEG_FAULT:
            pcb->estado = EXIT;
            log_info(logger, "## (%d) Pasa del estado EXEC al estado EXIT", pid);
            log_info(logger, "## (%d) finalizó su ejecución con motivo de SEG_FAULT", pid);
            break;
    }

}

t_pcb* buscarPcb(uint32_t pid) {
    for(int i = 0; i < list_size(listaPcbs); i++) {
        t_pcb* pcb = list_get(listaPcbs, i);
        if(pcb->pid == pid) return pcb;
    }
    return NULL;
}

t_modulo_io* buscarModulo(t_op_code tipo) {
    pthread_mutex_lock(&mutexModulosIO);
    for(int i=0; i < list_size(listaIO); i++){
        t_modulo_io* modulo = list_get(listaIO, i);
        if(modulo->tipo == tipo){
        pthread_mutex_unlock(&mutexModulosIO);
        return modulo;}
    }
    pthread_mutex_unlock(&mutexModulosIO);
    return NULL;
}

void manejarSyscallIO(int socketCliente){
    //recibo pid y motivo
    uint32_t pid;
    uint8_t tipoIO;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipoIO, sizeof(uint8_t), MSG_WAITALL);

    t_pcb* pcb = buscarPcb(pid);

    switch(tipoIO){
        case CPU_SCHED_SLEEP:{
            uint32_t tiempoSleep;
            recv(socketCliente, &tiempoSleep, sizeof(uint32_t), MSG_WAITALL);
            
            pcb->estado = BLOCK;
            pcb->blockedBy = "SLEEP";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);
            
            t_modulo_io* modulo = buscarModulo(SCHED_IO_SLEEP);
            //si esta ocupado el modulo, mandamos el proceso a la cola, sino le mandamos la operacion
            if(modulo->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tiempo      = tiempoSleep;
                queue_push(modulo->cola, pedido);
            } else {
                modulo->ocupado = true;
                t_op_code codigoOp = SCHED_IO_SLEEP;
                send(modulo->socket, &codigoOp,     sizeof(t_op_code),  0);
                send(modulo->socket, &pid,          sizeof(uint32_t),   0);
                send(modulo->socket, &tiempoSleep,  sizeof(uint32_t),   0);
            }
            
            break;
        }

        case CPU_SCHED_STDIN:{
            uint32_t dirLogica;
            uint32_t tamanio;
            recv(socketCliente, &dirLogica, sizeof(uint32_t), MSG_WAITALL);
            recv(socketCliente, &tamanio,   sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->dirLogica = dirLogica;
            pcb->blockedBy = "STDIN";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);

            t_modulo_io* moduloSTDIN = buscarModulo(SCHED_IO_STDIN);
            if(moduloSTDIN->ocupado) {
                t_pedido_io* pedido  = malloc(sizeof(t_pedido_io));
                pedido->pcb          = pcb;
                pedido->tamanio      = tamanio;
                queue_push(moduloSTDIN->cola, pedido);
            } else {
                moduloSTDIN->ocupado = true;
                t_op_code codigoOp = SCHED_IO_STDIN;
                send(moduloSTDIN->socket, &codigoOp,      sizeof(t_op_code), 0);
                send(moduloSTDIN->socket, &pid,           sizeof(uint32_t),  0);
                send(moduloSTDIN->socket, &tamanio,       sizeof(uint32_t),  0);
            }
            break;
        }
        case CPU_SCHED_STDOUT:{
            uint32_t dirLogica;
            uint32_t tamanio;
            recv(socketCliente, &dirLogica,     sizeof(uint32_t), MSG_WAITALL);
            recv(socketCliente, &tamanio,       sizeof(uint32_t), MSG_WAITALL);

            pcb->estado = BLOCK;
            pcb->blockedBy = "STDOUT";
            log_info(logger, "## (%d) Pasa del estado EXEC al estado BLOCK", pid);

            // enviamos datos a Kernel Memory
            t_op_code codigoOp = SCHED_MEM_LEER;
            send(socketKernelMemory, &codigoOp,     sizeof(t_op_code), 0);
            send(socketKernelMemory, &pid,          sizeof(uint32_t),  0);
            send(socketKernelMemory, &dirLogica,    sizeof(uint32_t),  0);
            send(socketKernelMemory, &tamanio,      sizeof(uint32_t),  0);

            // recibimos datos de Kernel Memory
            int size;
            void* datos = recibir_buffer(&size, socketKernelMemory);

            // mandamos datos al modulo IO
            t_modulo_io* moduloSTDOUT = buscarModulo(SCHED_IO_STDOUT);
            if(moduloSTDOUT->ocupado) {
                t_pedido_io* pedido = malloc(sizeof(t_pedido_io));
                pedido->pcb         = pcb;
                pedido->tamanio     = tamanio;
                queue_push(moduloSTDOUT->cola, pedido);
            }
            else {
                moduloSTDOUT->ocupado = true;
                t_op_code codigoOp = SCHED_IO_STDOUT;
                send(moduloSTDOUT->socket, &codigoOp,    sizeof(t_op_code),   0);
                send(moduloSTDOUT->socket, &pid,         sizeof(uint32_t),    0);
                enviar_buffer(moduloSTDOUT->socket, datos, size);
            }
            free(datos);
        
            break;
        }
    }
}

void manejarFinIO(int socketIO){

    uint32_t pid;
    recv(socketIO, &pid, sizeof(uint32_t), MSG_WAITALL);

    t_pcb* pcb = buscarPcb(pid);

    //si el proceso estaba blockeado por STDIN, le debe mandar el buffer a kernelMemory
    //si era SLEEP o STDOUT solo tiene que ponerlos en ready nuevamente
    if(strcmp(pcb->blockedBy, "STDIN") == 0) {
        int tamanio;
        void* bytes = recibir_buffer(&tamanio, socketIO);

        t_op_code codigoOp = CPU_MEM_ESCRIBIR;
        send(socketKernelMemory, &codigoOp, sizeof(t_op_code), 0);
        send(socketKernelMemory, &pid, sizeof(uint32_t), 0);
        send(socketKernelMemory, &pcb->dirLogica, sizeof(uint32_t), 0);
        enviar_buffer(socketKernelMemory, bytes, tamanio);
        free(bytes);
    } 

    //Pasamos proceso a ready
    pcb->estado = READY;
    pcb->blockedBy = NULL;
    log_info(logger, "## (%d) finalizó IO y pasa a READY / SUSP. READY", pid);

    pthread_mutex_lock(&mutexDispatcher);
    queue_push(scheduler->readyQueues[pcb->prioridad], pcb);
    pthread_cond_signal(&condDispatcher);
    pthread_mutex_unlock(&mutexDispatcher);

    //vemos si algun otro proceso esta esperando ese IO
    t_modulo_io* modulo = buscarModuloPorSocket(socketIO);
    
    if(!queue_is_empty(modulo->cola)) {
        t_pedido_io* siguiente  = queue_pop(modulo->cola);
        t_pcb* pcbSiguiente     = siguiente->pcb;

        switch(modulo->tipo) {
            case SCHED_IO_SLEEP:
                enviar_operacion(modulo->socket, SCHED_IO_SLEEP);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                send(modulo->socket, &siguiente->tiempo, sizeof(uint32_t), 0);
                break;
            case SCHED_IO_STDIN:
                enviar_operacion(modulo->socket, SCHED_IO_STDIN);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                send(modulo->socket, &siguiente->tamanio, sizeof(uint32_t), 0);
                break;
            case SCHED_IO_STDOUT: {

                //Repite logica con la syscallIO, podria abstraerse la comunicacion a una funcion
                t_op_code codigoOp = SCHED_MEM_LEER;
                send(socketKernelMemory, &codigoOp, sizeof(t_op_code), 0);
                send(socketKernelMemory, &pcbSiguiente->pid, sizeof(uint32_t),  0);
                send(socketKernelMemory, &pcbSiguiente->dirLogica, sizeof(uint32_t),  0);
                send(socketKernelMemory, &siguiente->tamanio, sizeof(uint32_t),  0);

                int size;
                void* datos = recibir_buffer(&size, socketKernelMemory);

                enviar_operacion(modulo->socket, SCHED_IO_STDOUT);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                enviar_buffer(modulo->socket, datos, size);
                free(datos);
                break;
            }
            default:
                log_error(logger, "## Tipo de IO desconocido: %d", modulo->tipo);
                break;
            
        }
        free(siguiente);
    }
    else {
        modulo->ocupado = false;
    }

}

t_modulo_io* buscarModuloPorSocket(int socketIO) {
    pthread_mutex_lock(&mutexModulosIO);

    t_modulo_io* resultado = NULL;
    for(int i = 0; i < list_size(listaIO); i++) {
        t_modulo_io* modulo = list_get(listaIO, i);

        if(modulo->socket == socketIO) {
            resultado = modulo;
            break;
        }
    }
    
    pthread_mutex_unlock(&mutexModulosIO);
    return resultado;
}

void manejarSyscallMutex(int socketCliente) {

    uint32_t pid;
    uint8_t tipo;
    recv(socketCliente, &pid, sizeof(uint32_t), MSG_WAITALL);
    recv(socketCliente, &tipo, sizeof(uint8_t), MSG_WAITALL);
    char* nombreMutex = recibir_string(socketCliente);

    t_pcb* pcb = buscarPcb(pid);

    switch(tipo) {
        case MUTEX_CREATE:
            crearMutex(nombreMutex);
            break;
        case MUTEX_LOCK:
            lockMutex(pcb, nombreMutex);
            break;
        case MUTEX_UNLOCK:
            unlockMutex(pcb, nombreMutex);
            break;
    }
    free(nombreMutex);
}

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

        siguiente->estado = READY;
        pthread_mutex_lock(&mutexDispatcher);
        queue_push(scheduler->readyQueues[siguiente->prioridad], siguiente);
        pthread_cond_signal(&condDispatcher);
        pthread_mutex_unlock(&mutexDispatcher);
    }

}

t_mutex* buscarMutex(char* nombre) {
    for(int i=0; i < list_size(scheduler->listaMutex); i++){
        t_mutex* mutex = list_get(scheduler->listaMutex, i);
        if(mutex->nombre == nombre) return mutex;
    }
    return NULL;
}