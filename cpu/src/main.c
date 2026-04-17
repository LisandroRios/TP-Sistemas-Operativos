#include <utils/utils.h>

t_log* logger_cpu;
t_config* config_cpu;
int fd_memoria;                    
t_list* lista_memory_sticks;       
pthread_mutex_t mutex_memory_sticks; 

void* escuchar_kernel_memory(void* arg) {
    while(1) {
        t_op_code codigo;
        recv(fd_memoria, &codigo, sizeof(t_op_code), 0);
        if(codigo == NUEVO_MEMORY_STICK) {
            char* ip = recibir_string(fd_memoria);
            char* puerto = recibir_string(fd_memoria);
            int fd_ms = crear_conexion(ip, puerto);
             if(fd_ms < 0) {
                log_error(logger_cpu, "No se pudo conectar al Memory Stick");
                free(ip);
                free(puerto);
                continue;
            }
            enviar_operacion(fd_ms, HANDSHAKE_CPU);
            log_info(logger_cpu, "## Conectado a Memory Stick en %s:%s", ip, puerto);
            int* fd_heap = malloc(sizeof(int));
            *fd_heap = fd_ms;
            pthread_mutex_lock(&mutex_memory_sticks);
            // agregar fd_ms a una lista global de memory sticks
            list_add(lista_memory_sticks, fd_heap);
            pthread_mutex_unlock(&mutex_memory_sticks);
            free(ip);
            free(puerto);
        }
    }
}

int main(int argc, char* argv[]){
    //levanto CPU
    //int conexionScheduler = crear_conexion("127.0.0.1", "23323"); 
    lista_memory_sticks = list_create();
    pthread_mutex_init(&mutex_memory_sticks, NULL);
    
    logger_cpu = log_create("cpu.log", "CPU", true, LOG_LEVEL_INFO);
    config_cpu = config_create(argv[1]);

    log_info(logger_cpu, "Iniciando CPU %s...", argv[2]);

    //conexion a kernel memory
    char* ip_memoria = config_get_string_value(config_cpu, "IP_KERNEL_MEMORY");
    char* puerto_memoria = config_get_string_value(config_cpu, "PUERTO_KERNEL_MEMORY");

    fd_memoria = crear_conexion(ip_memoria, puerto_memoria);
    if (fd_memoria != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Memory");
        enviar_operacion(fd_memoria, HANDSHAKE_CPU);
        pthread_t hilo_memory;
        pthread_create(&hilo_memory, NULL, escuchar_kernel_memory, NULL);
        pthread_detach(hilo_memory);
    }

    //conexion a kernel scheduler
    char* ip_kernel = config_get_string_value(config_cpu, "IP_KERNEL_SCHEDULER");
    char* puerto_kernel = config_get_string_value(config_cpu, "PUERTO_KERNEL_SCHEDULER");

    int fd_kernel = crear_conexion(ip_kernel, puerto_kernel);
    if (fd_kernel != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Scheluder");
    }

    while (1){
        sleep(10);
    }
    return 0;
}