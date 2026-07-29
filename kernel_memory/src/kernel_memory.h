#ifndef KERNEL_MEMORY_H
#define KERNEL_MEMORY_H

#include <utils/utils.h>
#include <commons/collections/list.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

// ─── VARIABLES GLOBALES ────────────────────────────────────────────────────
extern t_list* lista_cpus;
extern t_list* lista_memory_sticks;
extern t_list* lista_procesos;
extern t_list* lista_huecos_libres; // Administra el espacio libre
extern t_list* lista_bloques_swap_libres; // Administra los bloques libres del archivo de SWAP

extern pthread_mutex_t mutex_cpus;
extern pthread_mutex_t mutex_procesos;
extern pthread_mutex_t mutex_memory_sticks;
extern pthread_mutex_t mutex_memoria; // Protege las lecturas/escrituras y la tabla

extern char* scripts_basepath;
extern int instruction_delay;
extern int segment_max_size;      
extern char* allocation_strategy; // BEST o WORST
extern int compaction_delay;      
extern uint32_t memoria_total_sistema; // Crece cuando se conectan Memory Sticks

extern int socket_swap;
extern int swap_block_size;
extern int swap_file_size;
extern int socket_notif_scheduler;

// ─── ESTRUCTURAS ───────────────────────────────────────────────────────────

// Define un espacio vacío en la memoria principal
typedef struct {
    uint32_t base;
    uint32_t tamaño;
} t_hueco;

// NUEVO: Le enseñamos a Kernel Memory qué es un segmento
// Esta en el cpu.h pero lo vuelvo a poner aca
// enSwap distingue qué significa "base": si es false, es una dirección física
// de RAM; si es true, es un número de bloque de SWAP (rangos numéricos
// distintos que pueden coincidir en valor, así que hay que consultar siempre
// este flag antes de interpretar base).
typedef struct {
    int id;
    uint32_t base;
    uint32_t tamaño;
    bool enSwap;
} t_segmento;

// Rango de bloques libres en el archivo de SWAP (mismo rol que t_hueco pero
// indexado en bloques en vez de bytes).
typedef struct {
    int bloqueInicio;
    int cantidad;
} t_bloqueSwapLibre;

// Proceso (ahora con la tabla de segmentos)
typedef struct {
    uint32_t pid;  
    char** instrucciones; 
    int total_instrucciones;
    t_registros registros; 
    t_list* tabla_segmentos; 
} t_proceso;

// Info de Memory Sticks conectados
typedef struct {
    char* ip;
    char* puerto;
    int socket_fd;
    uint32_t base_fisica;
    uint32_t tamaño;
} t_info_memory_stick;

// Resultado de intentar crear un segmento: ALLOC_PENDIENTE distingue el caso
// de fragmentacion externa (se disparo una compactacion, hay que reintentar
// mas adelante) de un ALLOC_ERROR real (no entra ni compactando).
typedef enum {
    ALLOC_OK,
    ALLOC_ERROR,
    ALLOC_PENDIENTE
} t_resultado_alloc;

// PID informativo para notificar_memoria_corrupta cuando la caída del Memory
// Stick la detecta el monitor pasivo (monitorear_memory_sticks) y no un
// acceso puntual de algún proceso: no hay un PID real que "disparó" nada.
#define PID_DESCONEXION_PASIVA ((uint32_t)-1)

// ─── FUNCIONES DE MEMORIA (memoria.c) ──────────────────────────────────────
void inicializar_estructuras_memoria();
uint32_t registrar_nuevo_memory_stick(int socket, char* ip, char* puerto, int tamaño);
t_resultado_alloc crear_segmento(t_proceso* proceso, int id_segmento, uint32_t tamaño);
void eliminar_segmento(t_proceso* proceso, int id_segmento);
void compactar_memoria();
void suspender_proceso(t_proceso* proceso);
bool dessuspender_proceso(t_proceso* proceso);
bool leer_segmento_swap(t_proceso* proceso, t_segmento* seg, uint32_t desplazamiento,
                        uint32_t tamanio, void* out);
bool escribir_segmento_swap(t_proceso* proceso, t_segmento* seg, uint32_t desplazamiento,
                            uint32_t tamanio, void* datos);
void inicializar_swap_libre();
bool ms_send_check(int socket_ms, const void* buf, size_t len);
bool ms_recv_check(int socket_ms, void* buf, size_t len);
void notificar_memoria_corrupta(uint32_t pid, int socket_ms);
void* monitorear_memory_sticks(void* arg);

// ─── FUNCIONES DE OTROS MÓDULOS ────────────────────────────────────────────

// main.c
void* handler_cliente(void* arg);
void notificar_nuevo_memory_stick(char* ip, char* puerto, uint32_t base_fisica, uint32_t tamaño);

// procesos.c
t_proceso* crear_proceso(uint32_t pid, char* script_path);
t_proceso* buscar_proceso(uint32_t pid);
void finalizar_proceso(uint32_t pid);

// cpu.c
void atender_cpu(int socket);
int obtener_socket_ms(uint32_t direccion_fisica, uint32_t* offset_interno, uint32_t* tamanio_disponible);
bool leer_memoria_fisica(uint32_t dir_fisica, uint32_t tamanio, void* out, uint32_t pid);
bool escribir_memoria_fisica(uint32_t dir_fisica, uint32_t tamanio, const void* datos, uint32_t pid);

// scheduler.c
void atender_scheduler(int socket);

#endif