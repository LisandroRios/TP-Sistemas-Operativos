#include <utils/utils.h>
#include "kernel_memory.h"

t_list* lista_cpus;
t_list* lista_memory_sticks;
t_list* lista_procesos;

pthread_mutex_t mutex_cpus;
pthread_mutex_t mutex_procesos;
pthread_mutex_t mutex_memory_sticks;

char* scripts_basepath;
int instruction_delay;

int main(int argc, char* argv[]) {
    
    lista_cpus = list_create();
    lista_memory_sticks = list_create();
    lista_procesos = list_create();                   
    pthread_mutex_init(&mutex_cpus, NULL);
    pthread_mutex_init(&mutex_procesos, NULL);
    pthread_mutex_init(&mutex_memory_sticks, NULL);
    
    t_config* config = config_create(argv[1]);

    char* nivelLog      = config_get_string_value(config, "LOG_LEVEL");
    char* puertoEscucha = config_get_string_value(config, "PUERTO_ESCUCHA");
    scripts_basepath    = config_get_string_value(config, "SCRIPTS_BASEPATH");
    instruction_delay   = config_get_int_value(config, "INSTRUCTION_DELAY");

    logger = log_create("log.log", "Memory", 1, log_level_from_string(nivelLog));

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

void* handler_cliente(void* arg) {
    int socket = *(int*)arg; //casteamos a puntero a int y desreferenciamos para obtener valor del socket
    free(arg); //ya con el valor liberamos el malloc del main

    // leer el handshake inicial
    t_op_code codigo;
    recv(socket, &codigo, sizeof(t_op_code), 0);

    switch(codigo) {
        case HANDSHAKE_CPU: {
            log_info(logger, "## CPU Conectada");
            int* fd_cpu = malloc(sizeof(int));
            *fd_cpu = socket;

            pthread_mutex_lock(&mutex_cpus);//mutex para la lista de cpus
            list_add(lista_cpus, fd_cpu);



            // notificarle los memory sticks que ya existen
            for (int i = 0; i < list_size(lista_memory_sticks); i++) {
                t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
                enviar_operacion(socket, NUEVO_MEMORY_STICK);
                enviar_string(socket, ms->ip);
                enviar_string(socket, ms->puerto);
            }
            pthread_mutex_unlock(&mutex_cpus);//libero el mutex

            atender_cpu(socket);  // ← acá el hilo se queda atendiendo
            // cuando atender_cpu retorna, la CPU se desconectó
            // sacar el fd de la lista
            return NULL;  // ← no ejecutar el HANDSHAKE_OK + close de abajo
            /*
            pthread_mutex_lock(&mutex_cpus);
            list_remove_element(lista_cpus, fd_cpu);
            pthread_mutex_unlock(&mutex_cpus);
            free(fd_cpu);
            return NULL;*/
        };
            
        case HANDSHAKE_IO:
            log_info(logger, "## IO Conectada a memory");
            break;
        case HANDSHAKE_MEMORY_STICK: {
            char* ip = recibir_string(socket);
            char* puerto = recibir_string(socket);
            int tamanio;
            recv(socket, &tamanio, sizeof(int), MSG_WAITALL);
            log_info(logger, "## Memory Stick de %d bytes Conectada", tamanio);


            // guardar info
            t_info_memory_stick* memoryStick  = malloc(sizeof(t_info_memory_stick));
            memoryStick ->ip = strdup(ip);
            memoryStick ->puerto = strdup(puerto);
            pthread_mutex_lock(&mutex_memory_sticks);
            list_add(lista_memory_sticks, memoryStick );
            pthread_mutex_unlock(&mutex_memory_sticks);
            //notificar_nuevo_memory_stick(ip, puerto);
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
            atender_scheduler(socket);
            return NULL;     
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