#ifndef INSTRUCCIONES_H_
#define INSTRUCCIONES_H_

#include "cpu.h"

void ejecutar_set(char* registro, char* valor, t_contexto* contexto);
void ejecutar_sum(char* dest, char* orig, t_contexto* contexto);
bool ejecutar_jnz(char* registro, char* instruccion, t_contexto* contexto);
void ejecutar_noop();

#endif