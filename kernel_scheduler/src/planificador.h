#ifndef PLANIFICADOR_H_
#define PLANIFICADOR_H_

#include "main.h"

void inicializarScheduler(bool conDesalojo, int cantColas, char** algoritmoColas);
t_pcb* crearPcb(int pid, char* scriptPath, int priority);
// Prioridad "real" a efectos de scheduling: la heredada (prioridadTemporal)
// si hay una activa, sino la de base. Usar esta función en cualquier lugar
// que decida colas, desalojos o el orden entre procesos por prioridad -
// nunca leer pcb->prioridad directo para eso.
int prioridadEfectiva(t_pcb* pcb);
void admitirProceso(t_scheduler* scheduler, t_pcb* pcb);
t_pcb* buscarPcb(uint32_t pid);
bool todasLasColasVacias();
void* dispatcher(void* arg);
void* timerQuantum(void* arg);
void* timerManager(void* arg);
void lanzarTimerSuspension(uint32_t pid, int generacionBloqueo);
void cancelarTimerSuspension(uint32_t pid);
void encolarEnReady(t_pcb* pcb);
void encolarAlPrincipioDeReady(t_pcb* pcb);
void eliminarPcb(uint32_t pid);

#endif 