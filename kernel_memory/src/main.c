#include <utils/utils.h>
#include "kernel_memory.h"

// ─── DEFINICIÓN DE VARIABLES GLOBALES Viejas y Nuevas ──────────
t_list* lista_cpus;
t_list* lista_memory_sticks;
t_list* lista_procesos;
t_list* lista_huecos_libres; // NUEVA
t_list* lista_bloques_swap_libres;

pthread_mutex_t mutex_cpus;
pthread_mutex_t mutex_procesos;
pthread_mutex_t mutex_memory_sticks;
pthread_mutex_t mutex_memoria; // NUEVA

char* scripts_basepath;
int instruction_delay;
int segment_max_size;          // NUEVA
char* allocation_strategy;     // NUEVA
int compaction_delay;          // NUEVA
uint32_t memoria_total_sistema;// NUEVA

int socket_swap = -1;
int swap_block_size = 0;
int swap_file_size = 0;
int socket_notif_scheduler = -1;


int main(int argc, char* argv[]) {

    // 1. Inicialización de listas y mutex
    lista_cpus = list_create();
    lista_memory_sticks = list_create();
    lista_procesos = list_create();     
    lista_huecos_libres = list_create();
    lista_bloques_swap_libres = list_create();
    
    pthread_mutex_init(&mutex_cpus, NULL);
    pthread_mutex_init(&mutex_procesos, NULL);
    pthread_mutex_init(&mutex_memory_sticks, NULL);
    pthread_mutex_init(&mutex_memoria, NULL); // NUEVA
    
    // 2. Lectura del archivo de configuración
    t_config* config = config_create(argv[1]);

    char* nivelLog      = config_get_string_value(config, "LOG_LEVEL");
    char* puertoEscucha = config_get_string_value(config, "PUERTO_ESCUCHA");
    scripts_basepath    = config_get_string_value(config, "SCRIPTS_BASEPATH");
    instruction_delay   = config_get_int_value(config, "INSTRUCTION_DELAY");
    
    // NUEVAS LECTURAS
    segment_max_size    = config_get_int_value(config, "SEGMENT_MAX_SIZE");
    allocation_strategy = strdup(config_get_string_value(config, "ALLOCATION_STRATEGY"));
    compaction_delay    = config_get_int_value(config, "COMPACTION_DELAY");

    logger = log_create("log.log", "Memory", 1, log_level_from_string(nivelLog));

    // 3. Inicializar las estructuras de memoria vacías antes de arrancar el server
    inicializar_estructuras_memoria();

    int socketMemory = iniciar_servidor(puertoEscucha);
    if (socketMemory < 0) {
        log_error(logger, "No se pudo iniciar el servidor");
        return -1;
    }
    log_info(logger, "Servidor listo para recibir conexiones");

    pthread_t hiloMonitoreoMS;
    pthread_create(&hiloMonitoreoMS, NULL, monitorear_memory_sticks, NULL);
    pthread_detach(hiloMonitoreoMS);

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

void notificar_nuevo_memory_stick(char* ip, char* puerto, uint32_t base_fisica, uint32_t tamaño) {
    pthread_mutex_lock(&mutex_cpus);
    for(int i = 0; i < list_size(lista_cpus); i++) {
        int* fd_cpu = list_get(lista_cpus, i);
        enviar_operacion(*fd_cpu, NUEVO_MEMORY_STICK);
        enviar_string(*fd_cpu, ip);
        enviar_string(*fd_cpu, puerto);
        send(*fd_cpu, &base_fisica, sizeof(uint32_t), 0);
        send(*fd_cpu, &tamaño,      sizeof(uint32_t), 0);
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
        case HANDSHAKE_CPU: {
            log_info(logger, "## CPU Conectada");
            int* fd_cpu = malloc(sizeof(int));
            *fd_cpu = socket;

            pthread_mutex_lock(&mutex_cpus);//mutex para la lista de cpus
            list_add(lista_cpus, fd_cpu);
            pthread_mutex_unlock(&mutex_cpus);//libero el mutex


            // notificarle los memory sticks que ya existen
            pthread_mutex_lock(&mutex_memory_sticks);
            for (int i = 0; i < list_size(lista_memory_sticks); i++) {
                t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
                enviar_operacion(socket, NUEVO_MEMORY_STICK);
                enviar_string(socket, ms->ip);
                enviar_string(socket, ms->puerto);
                send(socket, &ms->base_fisica, sizeof(uint32_t), 0);
                send(socket, &ms->tamaño,      sizeof(uint32_t), 0);
            }
            pthread_mutex_unlock(&mutex_memory_sticks);

            atender_cpu(socket);  // ← acá el hilo se queda atendiendo
            // cuando atender_cpu retorna, la CPU se desconectó
            // sacar el fd de la lista
            return NULL;  // ← no ejecutar el HANDSHAKE_OK + close de abajo
            
        };
            
        case HANDSHAKE_IO:
            log_info(logger, "## IO Conectada a memory");
            break;
        case HANDSHAKE_MEMORY_STICK: {
            // Completamos el handshake primero: el Memory Stick espera el HANDSHAKE_OK
            // antes de levantar su propio servidor y recién ahí manda NUEVO_MEMORY_STICK
            // (tamanio + ip + puerto) como mensaje aparte, no como parte del handshake.
            t_op_code ok = HANDSHAKE_OK;
            send(socket, &ok, sizeof(t_op_code), 0);

            t_op_code siguiente;
            recv(socket, &siguiente, sizeof(t_op_code), MSG_WAITALL);
            if (siguiente != NUEVO_MEMORY_STICK) {
                log_error(logger, "## Memory Stick: se esperaba NUEVO_MEMORY_STICK, llego opcode %d", siguiente);
                return NULL;
            }

            int tamanio;
            recv(socket, &tamanio, sizeof(int), MSG_WAITALL);
            char* ip = recibir_string(socket);
            char* puerto = recibir_string(socket);

            log_info(logger, "## Memory Stick de %d bytes Conectada", tamanio);
            uint32_t base_fisica = registrar_nuevo_memory_stick(socket, ip, puerto, tamanio);
            notificar_nuevo_memory_stick(ip, puerto, base_fisica, (uint32_t)tamanio);

            free(ip);
            free(puerto);
            return NULL;
        }
        case HANDSHAKE_SWAP: {
            // Recibir block_size y swap_file_size
            recv(socket, &swap_block_size, sizeof(int), MSG_WAITALL);
            recv(socket, &swap_file_size,  sizeof(int), MSG_WAITALL);

            socket_swap = socket;
            inicializar_swap_libre();

            log_info(logger, "## SWAP Conectado - Block Size: %d - File Size: %d",
                    swap_block_size, swap_file_size);

            // Confirmar al SWAP
            t_op_code ok = HANDSHAKE_OK;
            send(socket, &ok, sizeof(t_op_code), 0);

            // El hilo se queda vivo porque el socket lo necesitamos
            // para leer/escribir bloques durante la suspensión
            return NULL;
        }
        case HANDSHAKE_KERNEL_SCHEDULER: {
            log_info(logger, "## SCHEDULER Conectado");
            t_op_code ok = HANDSHAKE_OK;
            send(socket, &ok, sizeof(t_op_code), 0);
            atender_scheduler(socket);
            return NULL;
        }
        case HANDSHAKE_KERNEL_SCHEDULER_NOTIF: {
            socket_notif_scheduler = socket;
            log_info(logger, "## Scheduler conectado (canal de notificaciones) - FD: %d", socket);
            t_op_code ok = HANDSHAKE_OK;
            send(socket, &ok, sizeof(t_op_code), 0);
            // El hilo termina pero el socket queda vivo: se usa más adelante
            // para empujar notificaciones (compactación, memoria corrupta).
            return NULL;
        }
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