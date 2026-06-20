#ifndef INSTRUCCIONES_H_
#define INSTRUCCIONES_H_

#include "cpu.h"

// Parser
t_instruccion_code string_to_enum(char* nombre);

// Auxiliares
bool es_registro_8bit(char* reg);
void* obtener_puntero_a_registro(t_contexto* contexto, char* nombre_registro);

// Instrucciones que resuelve la CPU directamente
void ejecutar_noop(t_contexto* contexto);
bool ejecutar_set(char* registro, char* valor, t_contexto* contexto);
void ejecutar_sum(char* dest, char* orig, t_contexto* contexto);
void ejecutar_sub(char* reg_destino, char* reg_origen, t_contexto* contexto);
bool ejecutar_jnz(char* registro, char* instruccion, t_contexto* contexto);

// Instrucciones de memoria — retornan true si ocurrió un SEG_FAULT
// (en cuyo caso devolver_al_kernel ya fue llamado)
bool ejecutar_mov_in(char* registro, t_contexto* contexto);
bool ejecutar_mov_out(char* registro, t_contexto* contexto);
bool ejecutar_copy_mem(char* reg_tamaño, t_contexto* contexto);

// Syscalls — desalojan la CPU y notifican al Kernel Scheduler
void gestionar_syscalls(t_contexto* contexto, t_op_code motivo_op, char** partes);

#endif