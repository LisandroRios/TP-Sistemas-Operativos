#ifndef KERNEL_MEMORY_H
#define KERNEL_MEMORY_H

#include <utils/utils.h>
#include <commons/collections/list.h>
#include <stdint.h>
#include <math.h>

// ─── VARIABLES GLOBALES ────────────────────────────────────────────────────
extern t_list* lista_cpus;
extern t_list* lista_memory_sticks;
extern t_list* lista_procesos;
extern t_list* lista_huecos_libres; // NUEVO: Administra el espacio libre

extern pthread_mutex_t mutex_cpus;
extern pthread_mutex_t mutex_procesos;
extern pthread_mutex_t mutex_memory_sticks;
extern pthread_mutex_t mutex_memoria; // NUEVO: Protege las lecturas/escrituras y la tabla

extern char* scripts_basepath;
extern int instruction_delay;
extern int segment_max_size;      // NUEVO
extern char* allocation_strategy; // NUEVO: FIRST, BEST o WORST
extern int compaction_delay;      // NUEVO
extern uint32_t memoria_total_sistema; // NUEVO: Crece cuando se conectan Memory Sticks

// ─── ESTRUCTURAS ───────────────────────────────────────────────────────────

// Define un espacio vacío en la memoria principal
typedef struct {
    uint32_t base;
    uint32_t tamaño;
} t_hueco;

// Actualizado: Ahora tiene la tabla de segmentos
typedef struct {
    uint32_t pid;  
    char** instrucciones; 
    int total_instrucciones;
    t_registros registros; 
    t_list* tabla_segmentos; // NUEVO: t_segmento está definido en utils.h (o cpu.h)
} t_proceso;

typedef struct {
    char* ip;
    char* puerto;
    int socket_fd;       // NUEVO: Necesitamos el socket guardado para mandarle las lecturas!
    uint32_t base_fisica; // NUEVO: Dónde arranca este MS en la memoria global
    uint32_t tamaño;
} t_info_memory_stick;

// ─── FUNCIONES DE MEMORIA (memoria.c) ──────────────────────────────────────
void inicializar_estructuras_memoria();
void registrar_nuevo_memory_stick(int socket, char* ip, char* puerto, int tamaño);
bool crear_segmento(t_proceso* proceso, int id_segmento, uint32_t tamaño);
void eliminar_segmento(t_proceso* proceso, int id_segmento);
void compactar_memoria();

#endif