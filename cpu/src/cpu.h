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

// Memory Stick conectado directamente a esta CPU: fd + rango de direcciones
// fisicas globales que cubre, para poder rutear MOV_IN/MOV_OUT/COPY_MEM al
// stick correcto (antes siempre se usaba el primero conectado).
typedef struct {
    int fd;
    uint32_t base;
    uint32_t tamaño;
} t_ms_conectado;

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

// Resultado de pedir un MEM_ALLOC: MEM_ALLOC_PENDIENTE distingue el caso de
// fragmentacion externa (el proceso se bloquea y el Scheduler reintenta
// cuando termine la compactacion) de un MEM_ALLOC_ERROR real.
typedef enum {
    MEM_ALLOC_OK,
    MEM_ALLOC_ERROR,
    MEM_ALLOC_PENDIENTE
} t_resultado_mem_alloc;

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
// MEM_ALLOC: le pide al Scheduler que reenvie la operacion a Kernel Memory.
// Si vuelve MEM_ALLOC_OK, ya se refresco la tabla de segmentos local y el
// proceso sigue en la misma CPU. Si vuelve MEM_ALLOC_PENDIENTE, el llamador
// (execute(), case MEM_ALLOC) debe ceder la CPU: ya se le avisó al Scheduler
// que el proceso queda bloqueado esperando que termine una compactación.
t_resultado_mem_alloc solicitar_mem_alloc(t_contexto* contexto, int id_segmento, uint32_t tamanio);
// MEM_FREE: no tiene caso "pendiente" (liberar nunca requiere compactar), sigue
// devolviendo true/false (RESP_OK/RESP_ERROR), nunca cede la CPU.
bool solicitar_mem_free(t_contexto* contexto, int id_segmento);


#endif