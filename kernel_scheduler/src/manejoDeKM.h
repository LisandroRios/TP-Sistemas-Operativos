#ifndef MODULO_KM_H_
#define MODULO_KM_H_

#include "main.h"

void* escucharKernelMemory(void* arg);
bool avisarSuspensionAKM(uint32_t pid);
bool intentarDesuspenderUno(t_pcb* pcb);
void manejarMemoriaCorrupta();

#endif