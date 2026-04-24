#include <cpu.h>


t_log* logger_cpu;
t_config* config_cpu;
char* cpu_id;
int fd_memoria;
int fd_kernel_dispatch;
t_list* lista_memory_sticks;
pthread_mutex_t mutex_memory_sticks;


void inicializar_cpu(char* config_path, char* id) {
    cpu_id = strdup(id);
    config_cpu = config_create(config_path);
    logger_cpu = log_create("cpu.log", cpu_id, true, LOG_LEVEL_INFO);
    lista_memory_sticks = list_create();
    pthread_mutex_init(&mutex_memory_sticks, NULL);
}


void conectar_servidores() {
    //conexion a kernel memory
    char* ip_memoria = config_get_string_value(config_cpu, "IP_KERNEL_MEMORY");
    char* puerto_memoria = config_get_string_value(config_cpu, "PUERTO_KERNEL_MEMORY");
    fd_memoria = crear_conexion(ip_memoria, puerto_memoria);
    if (fd_memoria != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Memory");
        enviar_operacion(fd_memoria, HANDSHAKE_CPU);
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Memory");
    }

    //conexion a kernel scheduler
    char* ip_kernel = config_get_string_value(config_cpu, "IP_KERNEL_SCHEDULER");
    char* puerto_kernel = config_get_string_value(config_cpu, "PUERTO_KERNEL_SCHEDULER");
    fd_kernel_dispatch = crear_conexion(ip_kernel, puerto_kernel);
    if (fd_kernel_dispatch != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Scheduler");
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Scheduler");
    }
}


void* escuchar_kernel_memory(void* arg) {
    while(1) {
        t_op_code codigo;
        // validacion de conexion
        if (recv(fd_memoria, &codigo, sizeof(t_op_code), 0) <= 0) {
            log_error(logger_cpu, "Se perdió la conexión con Kernel Memory");
            break;
        }

        if(codigo == NUEVO_MEMORY_STICK) {
            char* ip = recibir_string(fd_memoria);
            char* puerto = recibir_string(fd_memoria);
            int fd_ms = crear_conexion(ip, puerto);
            
            if(fd_ms >= 0) {
                enviar_operacion(fd_ms, HANDSHAKE_CPU);
                log_info(logger_cpu, "## Conectado a Memory Stick en %s:%s", ip, puerto);
                
                int* fd_heap = malloc(sizeof(int));
                *fd_heap = fd_ms;
                
                pthread_mutex_lock(&mutex_memory_sticks);
                list_add(lista_memory_sticks, fd_heap);
                pthread_mutex_unlock(&mutex_memory_sticks);
            }
            free(ip); 
            free(puerto);
        }
    }
    return NULL;
}
