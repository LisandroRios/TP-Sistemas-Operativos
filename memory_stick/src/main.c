#include <utils/utils.h>

int main(int argc, char* argv[]) {
    t_log*    log;
    t_config* config;
    char*config_path;
    int tamanio;
    void* memoriaReservada;
    char* nivelDeLog;
    char* ipMemoryKernel;
    char* puertoKernelMemory;
    int socketMemoryKernel;
    char* puertoServidor;
    int socketServidor;
    if (argc < 3) {
        printf("Uso: ./memory_stick [config] [tamanio]\n");
        return 1;  // salir con error
    }

    config_path = argv[1];
    tamanio = atoi(argv[2]);
    
    memoriaReservada = malloc(tamanio);

    config = config_create(config_path);
    nivelDeLog = config_get_string_value(config, "LOG_LEVEL");
    ipMemoryKernel = config_get_string_value(config, "IP_KERNEL_MEMORY");
    puertoKernelMemory = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");

    log = log_create("logMemoryStick.log", "MemoryStick", 1, log_level_from_string(nivelDeLog));

    socketMemoryKernel = crear_conexion(ipMemoryKernel, puertoKernelMemory);

    if(socketMemoryKernel < 0){
        log_info(log, "Fallo en la conexion con Kernel Memory. ABORTANDO");
        exit(EXIT_FAILURE);
    }
    
    log_info(log, "## Conexion establecida con Kernel Memory");

    puertoServidor = config_get_string_value(config, "PUERTO_SERVIDOR_MEMORY_STICK");

    socketServidor = iniciar_servidor(puertoServidor);

    if(socketServidor < 0){
        log_info(log, "Fallo levantando el servidor Memory Stick. ABORTANDO");
        exit(EXIT_FAILURE);
    }

    log_info(log, "## Servidor levantado con exito");

    // Falta iniciar escucha e ir asignando hilos para las CPU's

	return 0;
}

