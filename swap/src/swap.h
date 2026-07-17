#ifndef SWAP_H_
#define SWAP_H_

#include <utils/utils.h>

int abrirArchivoSwap(char* path, int tamanioArchivo);
void atenderPedidos(int socketKernelMemory, int fdSwap, int blockSize, int fileSize);

#endif
