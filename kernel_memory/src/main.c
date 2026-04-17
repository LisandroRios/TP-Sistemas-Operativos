#include <utils/utils.h>

t_list* lista_cpus;
pthread_mutex_t mutex_cpus;

typedef struct {
    char* ip;
    char* puerto;
} t_info_memory_stick;

t_list* lista_memory_sticks; 

void notificar_nuevo_memory_stick(char* ip, char* puerto) {
    pthread_mutex_lock(&mutex_cpus);
    for (int i = 0; i < list_size(lista_cpus); i++) {
        int* fd_cpu = list_get(lista_cpus, i);
        enviar_operacion(*fd_cpu, NUEVO_MEMORY_STICK);
        enviar_string(*fd_cpu, ip);
        enviar_string(*fd_cpu, puerto);
    }
    pthread_mutex_unlock(&mutex_cpus);
}

void* handler_cliente(void* arg) {
    int socket = *(int*)arg; //casteamos a puntero a int y desreferenciamos para obtener valor del socket
    free(arg); //ya con el valor liberamos el malloc del main

    // leer el handshake inicial
    t_op_code codigo;
    recv(socket, &codigo, sizeof(t_op_code), 0);

    switch(codigo) {
        case HANDSHAKE_CPU:{
            log_info(logger, "## CPU Conectada");
            int* fd_cpu = malloc(sizeof(int));
            *fd_cpu = socket;
            pthread_mutex_lock(&mutex_cpus);
            list_add(lista_cpus, fd_cpu);
            // notificarle los memory sticks que ya existen
            for (int i = 0; i < list_size(lista_memory_sticks); i++) {
                t_info_memory_stick* memoryStick = list_get(lista_memory_sticks, i);
                enviar_operacion(socket, NUEVO_MEMORY_STICK);
                enviar_string(socket, memoryStick->ip);
                enviar_string(socket, memoryStick->puerto);
            }
            pthread_mutex_unlock(&mutex_cpus);
            return NULL;
        };
            // atender_cpu(socket);
        case HANDSHAKE_IO:
            log_error(logger, "## IO Conectada a memory");
            break;
        case HANDSHAKE_MEMORY_STICK: {
            char* ip = recibir_string(socket);
            char* puerto = recibir_string(socket);
            log_info(logger, "## Memory Stick Conectado");
                // guardar info
            t_info_memory_stick* memoryStick  = malloc(sizeof(t_info_memory_stick));
            memoryStick ->ip = strdup(ip);
            memoryStick ->puerto = strdup(puerto);
            list_add(lista_memory_sticks, memoryStick );
            notificar_nuevo_memory_stick(ip, puerto);
            free(ip);
            free(puerto);
            close(socket);
            return NULL;
        }
        case HANDSHAKE_SWAP:
            log_info(logger, "## SWAP Conectado");
            // atender_swap(socket);
            break;
        case HANDSHAKE_KERNEL_SCHEDULER:
            log_info(logger, "## SCHEDULER Conectado");
            // atender_scheduler(socket);
            break;       
        default:
            log_error(logger, "Handshake desconocido: %d", codigo);
            close(socket);
            return NULL;
    }

    t_op_code respuestaExitosa = HANDSHAKE_OK;
    send(socket, &respuestaExitosa, sizeof(t_op_code), 0);

    close(socket);
    return NULL;
}

int main(int argc, char* argv[]) {

    lista_cpus = list_create();
    lista_memory_sticks = list_create();  
    pthread_mutex_init(&mutex_cpus, NULL);

    logger = log_create("log.log", "Memory", 1, LOG_LEVEL_DEBUG);

    t_config* config = config_create(argv[1]);

    char* puertoEscucha = config_get_string_value(config, "PUERTO_ESCUCHA");


    int socketMemory = iniciar_servidor(puertoEscucha);
    if (socketMemory < 0) {
        log_error(logger, "No se pudo iniciar el servidor");
        return -1;
    }
    log_info(logger, "Servidor listo para recibir conexiones");


    while (1) {

        int socketCliente = esperar_cliente(socketMemory); //esperamos cliente
        if (socketCliente < 0) continue;

        int* fd = malloc(sizeof(int));
        *fd = socketCliente;

        pthread_t hilo;
        pthread_create(&hilo, NULL, handler_cliente , fd);
        pthread_detach(hilo);

    }

    return 0;
}