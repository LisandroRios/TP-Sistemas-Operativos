#include <utils/utils.h>

int main(int argc, char* argv[]) {
    
    logger = log_create("log.log", "Swap", 1, LOG_LEVEL_DEBUG);

    t_config* config = config_create(argv[1]);

    // leemos del config
    char* ipKernelMemory        = config_get_string_value(config, "IP_KERNEL_MEMORY");
    char* puertoKernelMemory    = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");

    int socketMemory = crear_conexion(ipKernelMemory, puertoKernelMemory); // nos conectamos a Memory
    if (socketMemory < 0) {
        log_error(logger, "Error al conectar a Kernel Memory");
    }
    log_info(logger, "## Conectado a Kernel Memory");

    //mandamos handshake al server
    t_op_code handshake = HANDSHAKE_SWAP;
    send(socketMemory, &handshake, sizeof(t_op_code), 0);

    //esperamos confirmacion por parte de memory
    t_op_code respuesta;
    recv(socketMemory, &respuesta, sizeof(t_op_code), 0);
    if(respuesta != HANDSHAKE_OK){
        log_error(logger, "Error al conectar con Kernel Memory");
        return -1;
    }

    return 0;
}
