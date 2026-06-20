#ifndef SEMAFOROS_H_
#define SEMAFOROS_H_

#include "main.h"

void crearMutex(char* nombre);
void lockMutex(t_pcb* pcb, char* nombre);
void unlockMutex(t_pcb* pcb, char* nombre);
t_mutex* buscarMutex(char* nombre);

#endif 