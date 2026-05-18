#ifndef CPU_H_
#define CPU_H_

#include <utils/utils.h>
#include <commons/log.h>

// log_warning puede no estar definido en todas las versiones de commons; lo definimos como fallback
#ifndef log_warning
#define log_warning(logger, ...) log_info(logger, "[WARN] " __VA_ARGS__)
#endif

//-------------------- ESTRUCTURAS ----------------------------

typedef struct {
    uint32_t PC;
    uint8_t AX, BX, CX, DX;
    uint32_t EAX, EBX, ECX, EDX;
    uint32_t SI; //direccion logica de mem - origen
    uint32_t DI; //direccion logica de mem - destino
} t_registros;

typedef struct {
    int pid;
    t_registros registros;
    t_list* tabla_segmentos;
} t_contexto;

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
    //syscalls
    MUTEX_CREATE,
    MUTEX_LOCK,
    MUTEX_UNLOCK,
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

//----------------------- FUNCIONES ---------------------------

void inicializar_cpu(char* config_path, char* id);
void conectar_servidores();
// recibir_opcode_km: lee el próximo op_code de KM, procesando NUEVO_MEMORY_STICK inline.
// Reemplaza al hilo escuchar_kernel_memory para evitar condición de carrera en fd_memoria.
op_code recibir_opcode_km();
void ciclo_de_instruccion(t_contexto* contexto);
char* fetch(t_contexto* contexto);
void* obtener_puntero_a_registro(t_contexto* contexto, char* nombre_registro);
void execute_con_resultado(t_instruccion_code codigo, char** partes, t_contexto* contexto, bool* modifico_pc, bool* seg_fault);
void checkInterrupt(t_contexto* contexto);
void devolver_al_kernel(t_contexto* contexto, op_code motivo, char** partes);
bool hay_interrupcion();
t_instruccion_code string_to_enum(char* nombre);
bool es_registro_8bit(char* reg);
uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion, t_contexto* contexto, bool* seg_fault_out);
void* hilo_escucha_interrupciones(void* arg);


#endif