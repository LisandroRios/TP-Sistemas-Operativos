#ifndef PLANIFICADOR_H_
#define PLANIFICADOR_H_

#include "main.h"

void inicializarScheduler(bool conDesalojo, int cantColas, char** algoritmoColas);
t_pcb* crearPcb(int pid, char* scriptPath, int priority);
void admitirProceso(t_scheduler* scheduler, t_pcb* pcb);
t_pcb* buscarPcb(uint32_t pid);
bool todasLasColasVacias();
void* dispatcher(void* arg);
void* timerQuantum(void* arg);
void lanzarTimerSuspension(uint32_t pid, int generacionBloqueo);
void encolarEnReady(t_pcb* pcb);
void encolarAlPrincipioDeReady(t_pcb* pcb);
void eliminarPcb(uint32_t pid);

#endif 