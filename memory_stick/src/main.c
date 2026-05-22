#include <utils/utils.h>

typedef struct {
    int    socketCPU;
    void*  memoria;
    int    tamanio;
} t_args_cpu;

void* atender_cpu(void* arg){
    printf("atendercpu");

    return NULL;
}

int main(int argc, char* argv[]) {
    t_log*    log;
    t_config* config;
    int socketCPU;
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
    if(config == NULL){
        //log_info(log, "No se especifico una configuracion o el path indicado es incorrecto. ABORTANDO");
        exit(EXIT_FAILURE);
    }
    nivelDeLog = config_get_string_value(config, "LOG_LEVEL");
    ipMemoryKernel = config_get_string_value(config, "IP_KERNEL_MEMORY");
    puertoKernelMemory = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");

    log = log_create("logMemoryStick.log", "MemoryStick", 1, log_level_from_string(nivelDeLog));

    socketMemoryKernel = crear_conexion(ipMemoryKernel, puertoKernelMemory);

    if(socketMemoryKernel < 0){
        log_info(log, "Fallo en la conexion con Kernel Memory. ABORTANDO");
        exit(EXIT_FAILURE);
    }
    enviar_operacion(socketMemoryKernel, HANDSHAKE_MEMORY_STICK);
    log_info(log, "## Conexion establecida con Kernel Memory");

     puertoServidor = config_get_string_value(config, "PUERTO_ESCUCHA");

    socketServidor = iniciar_servidor(puertoServidor);

    if(socketServidor < 0){
        log_info(log, "Fallo levantando el servidor Memory Stick. ABORTANDO");
        exit(EXIT_FAILURE);
    }

    log_info(log, "## Servidor levantado con exito");

    char* ip_propia = config_get_string_value(config, "IP_PROPIA");

    enviar_operacion(socketMemoryKernel, HANDSHAKE_MEMORY_STICK);
    enviar_string(socketMemoryKernel, ip_propia);
    enviar_string(socketMemoryKernel, puertoServidor);

    

    // Falta iniciar escucha e ir asignando hilos para las CPU's

    

    while(1){
        socketCPU = esperar_cliente(socketServidor);
        if (socketCPU < 0) continue;
        
        log_info(log, "## CPU <%i> Conectada",socketCPU);

        t_args_cpu* args = malloc(sizeof(t_args_cpu));
        args->socketCPU = socketCPU;
        args->memoria = memoriaReservada;
        args->tamanio = tamanio;

        pthread_t hilo;
        pthread_create(&hilo, NULL, atender_cpu, args);
        pthread_detach(hilo);

    }

	return 0;
}

