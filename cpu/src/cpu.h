#ifndef CPU_H_
#define CPU_H_

#include <utils/utils.h>
#include <commons/log.h>

//-------------------- ESTRUCTURAS ----------------------------

typedef struct {
    int id;
    uint32_t base;
    uint32_t tamaño;
} t_segmento;

//--------------------------- ENUMs ---------------------------

typedef enum {
    NOOP,
    SET,
    MOV_IN,
    MOV_OUT,
    SUM,
    SUB,
    JNZ,
    COPY_MEM,
    // Syscalls de mutex (enum propio de instrucciones, independiente de t_mutex_code)
    MUTEX_CREATE_INS,
    MUTEX_LOCK_INS,
    MUTEX_UNLOCK_INS,
    MEM_ALLOC,
    MEM_FREE,
    SLEEP,
    STDOUT,
    STDIN,
    INIT_PROC,
    EXIT,
    OP_ERROR
} t_instruccion_code;

//-------------------- VARIABLES GLOBALES ----------------------

extern t_log* logger_cpu;
extern t_config* config_cpu;
extern char* cpu_id;
extern int fd_memoria;
extern int fd_kernel_dispatch;
extern int fd_kernel_interrupt;
extern t_list* lista_memory_sticks;
extern pthread_mutex_t mutex_memory_sticks;
extern int tam_max_segmento;
extern uint32_t motivo_interrupcion_pendiente;

//----------------------- FUNCIONES ---------------------------

void inicializar_cpu(char* config_path, char* id);
void conectar_servidores();
// recibir_opcode_km: lee el próximo t_op_code de KM, procesando NUEVO_MEMORY_STICK inline.
// Reemplaza al hilo escuchar_kernel_memory para evitar condición de carrera en fd_memoria.
t_op_code recibir_opcode_km();
void ciclo_de_instruccion(t_contexto* contexto);
char* fetch(t_contexto* contexto);
void* obtener_puntero_a_registro(t_contexto* contexto, char* nombre_registro);
void devolver_al_kernel(t_contexto* contexto, t_op_code motivo_op, uint32_t motivo, char** partes);
bool hay_interrupcion();
t_instruccion_code string_to_enum(char* nombre);
bool es_registro_8bit(char* reg);
uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion, t_contexto* contexto, bool* seg_fault_out);
void* hilo_escucha_interrupciones(void* arg);
void execute(t_instruccion_code codigo, char** partes, t_contexto* contexto, bool* modifico_pc, bool* seg_fault, bool* debe_ceder_cpu);
// Chequeo NO bloqueante (recv con MSG_DONTWAIT) de una interrupcion pendiente en fd_kernel_dispatch.
// Reemplaza al hilo_escucha_interrupciones (que nunca se lanza) evitando el mismo problema
// de condicion de carrera que ya resuelve recibir_opcode_km() para fd_memoria.
void chequear_interrupcion_no_bloqueante();
// Espera bloqueante la confirmacion SCHED_RESP_MUTEX_LOCK tras un MUTEX_LOCK.
// Si en el medio llega una SCHED_INTERRUPCION_CPU, la drena y la deja pendiente
// para el proximo Check Interrupt, sin perderla.
bool esperar_confirmacion_mutex_lock(t_contexto* contexto);
// MEM_ALLOC/MEM_FREE: piden al Scheduler que reenvie la operacion a Kernel Memory
// (no ceden la CPU, el proceso sigue ejecutando en la misma CPU). Devuelven true
// si Kernel Memory respondio RESP_OK.
bool solicitar_mem_alloc(t_contexto* contexto, int id_segmento, uint32_t tamanio);
bool solicitar_mem_free(t_contexto* contexto, int id_segmento);


#endif