#include <utils/utils.h>

void* handler_cliente(void* arg) {
    int socket = *(int*)arg; //casteamos a puntero a int y desreferenciamos para obtener valor del socket
    free(arg); //ya con el valor liberamos el malloc del main

    // leer el handshake inicial
    t_op_code codigo;
    recv(socket, &codigo, sizeof(t_op_code), 0);

    switch(codigo) {
        case HANDSHAKE_CPU:
            log_info(logger, "## CPU Conectada");
            // atender_cpu(socket);
            break;
        case HANDSHAKE_IO:
            log_error(logger, "## IO Conectada a memory");
            break;
        case HANDSHAKE_MEMORY_STICK:
            log_info(logger, "## Memory Stick Conectado");
            // atender_memory_stick(socket);
            break;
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
            break;
    }

    t_op_code respuestaExitosa = HANDSHAKE_OK;
    send(socket, &respuestaExitosa, sizeof(t_op_code), 0);

    close(socket);
    return NULL;
}

int main(int argc, char* argv[]) {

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