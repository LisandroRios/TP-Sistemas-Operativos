#ifndef MANEJO_CPU_H_
#define MANEJO_CPU_H_

#include "main.h" // Incluimos tu archivo con las estructuras y variables globales compartidas

void* manejarConexionCpu(int socketCliente);
void encolarCpu(int socketCliente);
void manejarDesalojo(int socketCliente);
void manejarInitProc(int socketCliente);
void manejarSyscallIO(int socketCliente);
bool manejarSyscallMutex(int socketCliente);
void manejarSyscallMem(int socketCliente, t_op_code tipo);
void manejarMemAllocPendiente(int socketCliente);
void finalizarProceso(t_pcb* pcb, char* motivoTexto);

#endif 