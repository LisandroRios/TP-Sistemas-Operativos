#include <utils/utils.h>

typedef struct {
    int   socketCliente;
    void* memoria;
    int   tamanio;
    int   delay;
} t_args_cliente;

void* atenderCliente(void* arg);

int main(int argc, char* argv[]) {
    t_config* config;
    int socketCPU;
    void* memoriaReservada;
    int tamanio;
    char* nivelDeLog;
    char* ipMemoryKernel;
    char* puertoKernelMemory;
    int socketMemoryKernel;
    char* puertoServidor;
    int socketServidor;
    char* configPath;
    int memoryDelay;

    if (argc < 3) {
        printf("Uso: ./memory_stick [config] [tamanio]\n");
        return 1;
    }

    configPath = argv[1];
    tamanio = atoi(argv[2]);
    memoriaReservada = malloc(tamanio);

    config = config_create(configPath);
    if (config == NULL) {
        exit(EXIT_FAILURE);
    }

    nivelDeLog = config_get_string_value(config, "LOG_LEVEL");
    memoryDelay = config_get_int_value(config, "MEMORY_DELAY");
    ipMemoryKernel = config_get_string_value(config, "IP_KERNEL_MEMORY");
    puertoKernelMemory = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");

    logger = log_create("logMemoryStick.log", "MemoryStick", 1, log_level_from_string(nivelDeLog));

    socketMemoryKernel = crear_conexion(ipMemoryKernel, puertoKernelMemory);
    if (socketMemoryKernel < 0) {
        log_info(logger, "Fallo en la conexion con Kernel Memory. ABORTANDO");
        exit(EXIT_FAILURE);
    }

    if (realizarHandshake(socketMemoryKernel, HANDSHAKE_MEMORY_STICK, logger) < 0) {
        log_info(logger, "Handshake con Kernel Memory rechazado. ABORTANDO");
        exit(EXIT_FAILURE);
    }
    log_info(logger, "## Conectado a Kernel Memory");

    puertoServidor = config_get_string_value(config, "PUERTO_ESCUCHA");
    socketServidor = iniciar_servidor(puertoServidor);
    if (socketServidor < 0) {
        log_info(logger, "Fallo levantando el servidor Memory Stick. ABORTANDO");
        exit(EXIT_FAILURE);
    }
    log_info(logger, "## Servidor levantado con exito");

    char* ipPropia = config_get_string_value(config, "IP_PROPIA");

    enviar_operacion(socketMemoryKernel, NUEVO_MEMORY_STICK);
    send(socketMemoryKernel, &tamanio, sizeof(uint32_t), 0);
    enviar_string(socketMemoryKernel, ipPropia);
    enviar_string(socketMemoryKernel, puertoServidor);

    t_args_cliente* argsKernelMemory = malloc(sizeof(t_args_cliente));
    argsKernelMemory->socketCliente = socketMemoryKernel;
    argsKernelMemory->memoria = memoriaReservada;
    argsKernelMemory->tamanio = tamanio;
    argsKernelMemory->delay = memoryDelay;

    pthread_t hiloKernelMemory;
    pthread_create(&hiloKernelMemory, NULL, atenderCliente, argsKernelMemory);
    pthread_detach(hiloKernelMemory);

    while (1) {
        socketCPU = esperar_cliente(socketServidor);
        if (socketCPU < 0) continue;

        log_info(logger, "## CPU %i Conectada", socketCPU);

        t_args_cliente* args = malloc(sizeof(t_args_cliente));
        args->socketCliente = socketCPU;
        args->memoria = memoriaReservada;
        args->tamanio = tamanio;
        args->delay = memoryDelay;

        pthread_t hilo;
        pthread_create(&hilo, NULL, atenderCliente, args);
        pthread_detach(hilo);
    }

    return 0;
}


void* atenderCliente(void* arg) {
    t_args_cliente* args = (t_args_cliente*) arg;
    int   socket  = args->socketCliente;
    void* memoria = args->memoria;
    int   delay   = args->delay;
    free(args);

    while (1) {
        int operacion = recibir_operacion(socket);
        if (operacion == -1) break;

        if (operacion == MSTICK_LEER) {
            uint32_t direccion, tamanioLeer;
            recv(socket, &direccion, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &tamanioLeer, sizeof(uint32_t), MSG_WAITALL);

            usleep(delay * 1000);

            send(socket, (char*)memoria + direccion, tamanioLeer, 0);
            log_info(logger, "## Lectura de %u bytes", tamanioLeer);
        }
        else if (operacion == MSTICK_ESCRIBIR) {
            uint32_t direccion, tamanioEscribir;
            recv(socket, &direccion, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &tamanioEscribir, sizeof(uint32_t), MSG_WAITALL);

            void* datos = malloc(tamanioEscribir);
            recv(socket, datos, tamanioEscribir, MSG_WAITALL);

            usleep(delay * 1000);

            memcpy((char*)memoria + direccion, datos, tamanioEscribir);
            free(datos);

            enviar_operacion(socket, RESP_OK);
            log_info(logger, "## Escritura de %u bytes", tamanioEscribir);
        }
    }

    return NULL;
}
