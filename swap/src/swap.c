#include "swap.h"
#include <fcntl.h>

int abrirArchivoSwap(char* path, int tamanioArchivo) {
    int fd = open(path, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return -1;

    if (ftruncate(fd, tamanioArchivo) < 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void escribirBloque(int socket, int fd, int blockSize) {
    uint32_t numeroBloque;
    recv(socket, &numeroBloque, sizeof(uint32_t), MSG_WAITALL);

    void* contenido = malloc(blockSize);
    recv(socket, contenido, blockSize, MSG_WAITALL);

    pwrite(fd, contenido, blockSize, (off_t)numeroBloque * blockSize);
    free(contenido);

    log_info(logger, "## Escritura del bloque: %d", numeroBloque);

    t_op_code respuesta = RESP_OK;
    send(socket, &respuesta, sizeof(t_op_code), 0);
}

static void leerBloque(int socket, int fd, int blockSize) {
    uint32_t numeroBloque;
    recv(socket, &numeroBloque, sizeof(uint32_t), MSG_WAITALL);

    void* contenido = malloc(blockSize);
    pread(fd, contenido, blockSize, (off_t)numeroBloque * blockSize);

    log_info(logger, "## Lectura del bloque: %d", numeroBloque);

    // Bloque de tamaño fijo y conocido por ambos lados: se manda crudo,
    // sin el prefijo de longitud de enviar_buffer (asi lo lee Kernel Memory).
    send(socket, contenido, blockSize, 0);
    free(contenido);
}

void atenderPedidos(int socketKernelMemory, int fdSwap, int blockSize) {
    t_op_code operacion;
    while (recv(socketKernelMemory, &operacion, sizeof(t_op_code), MSG_WAITALL) > 0) {
        switch (operacion) {
            case SWAP_ESCRIBIR_BLOQUE:
                escribirBloque(socketKernelMemory, fdSwap, blockSize);
                break;
            case SWAP_LEER_BLOQUE:
                leerBloque(socketKernelMemory, fdSwap, blockSize);
                break;
            default:
                log_warning(logger, "## Operacion desconocida de Kernel Memory: %d", operacion);
                break;
        }
    }
    log_error(logger, "## Se perdio la conexion con Kernel Memory");
}
