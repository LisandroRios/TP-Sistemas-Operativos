#ifndef KERNEL_MEMORY_H
#define KERNEL_MEMORY_H

#include <utils/utils.h>
#include <commons/collections/list.h>
#include <stdint.h>


//Variables globales
extern t_list* lista_cpus;//lista con los sockets de las cpus conectadas
extern t_list* lista_memory_sticks;//lista de memory sticks conectadas (le mandamos su puerto a cpu para que se conecten con ellas)
extern t_list* lista_procesos;//Lista de todos los procesos del sistema

extern pthread_mutex_t mutex_cpus;//mutex para proteger la lista de cpus
extern pthread_mutex_t mutex_procesos;//mutex para proteger la lista de procesos
extern pthread_mutex_t mutex_memory_sticks;//mutex para proteger la lista de memorysticks

extern char* scripts_basepath;//carpeta base donde están los archivos de pseudocódigo
extern int instruction_delay;//El tiempo en milisegundos que KM espera antes de responder una instrucción (lo pide el enunciado)

// Como es un proceso 
typedef struct {
    uint32_t              pid;  //el id del proceso
    char**            instrucciones; // archivo de pseudocódigo asociado
    int      total_instrucciones;//cuantas instrucciones tiene el proceso en total
    t_registros        registros; // los registros del proceso (PC, AX, BX, CX, DX)
} t_proceso;

//info de los memory sticks conectados
typedef struct {
    char* ip;
    char* puerto;
} t_info_memory_stick;

//funciones de los diferentes modulos
// main.c
void* handler_cliente(void* arg);
void  notificar_nuevo_memory_stick(char* ip, char* puerto);

// procesos.c
t_proceso* crear_proceso(uint32_t pid, char* script_path);
t_proceso* buscar_proceso(uint32_t pid);
// void finalizar_proceso(int pid);

// cpu.c
void atender_cpu(int socket);

// scheduler.c
void atender_scheduler(int socket);

#endif