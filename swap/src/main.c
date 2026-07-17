#include <utils/utils.h>
#include "swap.h"

int main(int argc, char* argv[]) {

    logger = log_create("log.log", "Swap", 1, LOG_LEVEL_DEBUG);

    t_config* config = config_create(argv[1]);

    char* ipKernelMemory     = config_get_string_value(config, "IP_KERNEL_MEMORY");
    char* puertoKernelMemory = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");
    char* swapFilePath       = config_get_string_value(config, "SWAP_FILE_PATH");
    int swapFileSize         = config_get_int_value(config, "SWAP_FILE_SIZE");
    int blockSize            = config_get_int_value(config, "BLOCK_SIZE");

    int fdSwap = abrirArchivoSwap(swapFilePath, swapFileSize);
    if (fdSwap < 0) {
        log_error(logger, "## No se pudo abrir el archivo de swap: %s", swapFilePath);
        return -1;
    }

    int socketMemory = crear_conexion(ipKernelMemory, puertoKernelMemory);
    if (socketMemory < 0) {
        log_error(logger, "## Error al conectar a Kernel Memory");
        return -1;
    }

    // Handshake manual (no usamos realizarHandshake): Kernel Memory espera
    // recibir block_size y file_size ANTES de contestar HANDSHAKE_OK.
    t_op_code handshake = HANDSHAKE_SWAP;
    send(socketMemory, &handshake,    sizeof(t_op_code), MSG_NOSIGNAL);
    send(socketMemory, &blockSize,    sizeof(int), MSG_NOSIGNAL);
    send(socketMemory, &swapFileSize, sizeof(int), MSG_NOSIGNAL);

    t_op_code respuesta;
    recv(socketMemory, &respuesta, sizeof(t_op_code), MSG_WAITALL);
    if (respuesta != HANDSHAKE_OK) {
        log_error(logger, "## Error al conectar con Kernel Memory");
        return -1;
    }
    log_info(logger, "## Conectado a Kernel Memory");

    atenderPedidos(socketMemory, fdSwap, blockSize, swapFileSize);

    close(fdSwap);
    config_destroy(config);
    return 0;
}
