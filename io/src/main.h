#ifndef MAIN_H_
#define MAIN_H_

#include <utils/utils.h>

// Ejecuta un sleep por el tiempo que manda el scheduler
void ejecutar_sleep(int socketScheduler, int pid);

// Lee del teclado y manda los bytes al scheduler
void ejecutar_stdin(int socketScheduler, int pid);

// Recibe bytes del scheduler y los imprime en pantalla
void ejecutar_stdout(int socketScheduler, int pid);

#endif