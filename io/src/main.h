#ifndef MAIN_H_
#define MAIN_H_

#include <utils/utils.h>

// Ejecuta un sleep por el tiempo que manda el scheduler
void ejecutar_sleep(int socketScheduler, uint32_t pid);

// Lee del teclado. Devuelve los bytes leidos por parametro (el llamador los manda
// DESPUES de IO_FIN_OPERACION+pid, para respetar el orden que espera el Scheduler).
void ejecutar_stdin(int socketScheduler, uint32_t pid, void** buffer_out, uint32_t* cantidad_out);

// Recibe bytes del scheduler y los imprime en pantalla
void ejecutar_stdout(int socketScheduler, uint32_t pid);

#endif