#ifndef KERNEL_MEMORY_H
#define KERNEL_MEMORY_H

#include <utils/utils.h>
#include <commons/collections/list.h>
#include <stdint.h>

// Registros de la CPU 
typedef struct {
    uint32_t PC;
    uint8_t  AX, BX, CX, DX;
    uint32_t EAX, EBX, ECX, EDX;
    uint32_t SI, DI;
} t_registros_cpu;

// Contexto de ejecución por proceso 
typedef struct {
    int              pid;
    t_registros_cpu  registros;   // copia de los registros cuando el proceso no está en CPU
    char*            path_instrucciones; // archivo de pseudocódigo asociado
    t_list*          tabla_segmentos;    // vacía en CK2, se usa en CK3
} t_contexto_proceso;

// Tabla global de procesos
extern t_list*          tabla_procesos;
extern pthread_mutex_t  mutex_tabla_procesos;

// Config global 
extern char* scripts_basepath;     // SCRIPTS_BASEPATH del config
extern int   instruction_delay_ms; // INSTRUCTION_DELAY del config

// Funciones 
t_contexto_proceso* buscar_proceso(int pid);
void                crear_proceso(int pid, char* path_relativo);
void                finalizar_proceso(int pid);

void atender_cpu(int socket);
void atender_scheduler(int socket);

#endif