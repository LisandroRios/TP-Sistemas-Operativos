#include <utils/utils.h>

t_log* logger_cpu;
t_config* config_cpu;

int main(int argc, char* argv[]){
    //levanto CPU
    //int conexionScheduler = crear_conexion("127.0.0.1", "23323"); 
    
    logger_cpu = log_create("cpu.log", "CPU", true, LOG_LEVEL_INFO);
    config_cpu = config_create(argv[1]);

    log_info(logger_cpu, "Iniciando CPU %s...", argv[2]);

    //conexion a kernel memory
    char* ip_memoria = config_get_string_value(config_cpu, "IP_KERNEL_MEMORY");
    char* puerto_memoria = config_get_string_value(config_cpu, "PUERTO_KERNEL_MEMORY");

    int fd_memoria = crear_conexion(ip_memoria, puerto_memoria);
    if (fd_memoria != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Memory");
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