#ifndef INSTRUCCIONES_H_
#define INSTRUCCIONES_H_

#include "cpu.h"

bool ejecutar_set(char* registro, char* valor, t_contexto* contexto);
void ejecutar_sum(char* dest, char* orig, t_contexto* contexto);
void ejecutar_sub(char* reg_destino, char* reg_origen, t_contexto* contexto);
bool ejecutar_jnz(char* registro, char* instruccion, t_contexto* contexto);
void ejecutar_noop(t_contexto* contexto);
void ejecutar_mov_in(char* registro, t_contexto* contexto);
void ejecutar_mov_out(char* registro, t_contexto* contexto);
void ejecutar_copy_mem(char* reg_tamaño, t_contexto* contexto);
void gestionar_syscalls(t_contexto* contexto, op_code motivo, char** partes);

#endif