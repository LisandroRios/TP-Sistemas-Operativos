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

static bool bloqueValido(uint32_t numeroBloque, int blockSize, int fileSize) {
    return (off_t)numeroBloque * blockSize + blockSize <= (off_t)fileSize;
}

static void escribirBloque(int socket, int fd, int blockSize, int fileSize) {
    uint32_t numeroBloque;
    recv(socket, &numeroBloque, sizeof(uint32_t), MSG_WAITALL);

    void* contenido = malloc(blockSize);
    recv(socket, contenido, blockSize, MSG_WAITALL);

    t_op_code respuesta;
    if (bloqueValido(numeroBloque, blockSize, fileSize)) {
        pwrite(fd, contenido, blockSize, (off_t)numeroBloque * blockSize);
        log_info(logger, "## Escritura del bloque: %d", numeroBloque);
        respuesta = RESP_OK;
    } else {
        log_error(logger, "## Bloque %d fuera de rango (archivo de %d bytes, bloques de %d) - escritura rechazada",
                  numeroBloque, fileSize, blockSize);
        respuesta = RESP_ERROR;
    }
    free(contenido);

    send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
}

static void leerBloque(int socket, int fd, int blockSize, int fileSize) {
    uint32_t numeroBloque;
    recv(socket, &numeroBloque, sizeof(uint32_t), MSG_WAITALL);

    // calloc en vez de malloc: si el bloque pedido esta fuera de rango,
    // devolvemos ceros en vez de filtrar memoria del heap sin inicializar.
    void* contenido = calloc(1, blockSize);
    if (bloqueValido(numeroBloque, blockSize, fileSize)) {
        pread(fd, contenido, blockSize, (off_t)numeroBloque * blockSize);
        log_info(logger, "## Lectura del bloque: %d", numeroBloque);
    } else {
        log_error(logger, "## Bloque %d fuera de rango (archivo de %d bytes, bloques de %d) - se devuelve vacio",
                  numeroBloque, fileSize, blockSize);
    }

    // Bloque de tamaño fijo y conocido por ambos lados: se manda crudo,
    // sin el prefijo de longitud de enviar_buffer (asi lo lee Kernel Memory).
    send(socket, contenido, blockSize, MSG_NOSIGNAL);
    free(contenido);
}

void atenderPedidos(int socketKernelMemory, int fdSwap, int blockSize, int fileSize) {
    t_op_code operacion;
    while (recv(socketKernelMemory, &operacion, sizeof(t_op_code), MSG_WAITALL) > 0) {
        switch (operacion) {
            case SWAP_ESCRIBIR_BLOQUE:
                escribirBloque(socketKernelMemory, fdSwap, blockSize, fileSize);
                break;
            case SWAP_LEER_BLOQUE:
                leerBloque(socketKernelMemory, fdSwap, blockSize, fileSize);
                break;
            default:
                log_warning(logger, "## Operacion desconocida de Kernel Memory: %d", operacion);
                break;
        }
    }
    log_error(logger, "## Se perdio la conexion con Kernel Memory");
}
