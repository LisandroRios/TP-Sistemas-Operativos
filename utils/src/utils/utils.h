#ifndef UTILS_UTILS_H_
#define UTILS_UTILS_H_

#include<stdio.h>
#include<stdlib.h>
#include<signal.h>
#include<unistd.h>
#include<sys/socket.h>
#include<netdb.h>
#include<netinet/tcp.h>
#include<string.h>
#include<commons/log.h>
#include <pthread.h>
#include <commons/config.h>

extern t_log* logger;


typedef enum {
    HANDSHAKE_CPU,
    HANDSHAKE_IO,
    HANDSHAKE_MEMORY_STICK,
    HANDSHAKE_SWAP,
    HANDSHAKE_KERNEL_SCHEDULER,
    HANDSHAKE_KERNEL_SCHEDULER_NOTIF,
    HANDSHAKE_OK,
    NUEVO_MEMORY_STICK,

    /* Scheduler <-> CPU */
    SCHED_DESPACHAR_PROCESO,
    CPU_PROCESO_DESALOJADO,
    CPU_SYSCALL_IO,
    CPU_SCHED_SLEEP,
    CPU_SCHED_STDIN,
    CPU_SCHED_STDOUT,
    CPU_SYSCALL_MUTEX,
    CPU_SYSCALL_INIT_PROC,
    CPU_SYSCALL_MEM_ALLOC_PENDIENTE, // CPU->Scheduler: el proceso se bloquea esperando que Kernel Memory pueda crear un segmento tras una compactacion. Payload: int idSegmento, uint32_t tamanio
    SCHED_INTERRUPCION_CPU,
    SCHED_RESP_MUTEX_LOCK, // Scheduler->CPU: confirmacion tras MUTEX_LOCK. Payload: uint8_t bloqueo (1=BLOCK, 0=tomo el mutex)

    /* Scheduler <-> Kernel Memory */
    SCHED_CREAR_PROCESO,
    SCHED_FINALIZAR_PROCESO,
    SCHED_MEM_LEER,
    SCHED_MEM_ESCRIBIR,
    MEM_NOTIFICAR_COMPACTACION,
    MEM_FIN_COMPACTACION,
    MEM_NUEVA_MEMORIA,
    MEM_MEMORIA_CORRUPTA,
    SCHED_SUSPENDER_PROCESO,
    SCHED_DESSUSPENDER_PROCESO,

    /* CPU <-> Kernel Memory */
    CPU_FETCH_INSTRUCCION,
    MEM_RESPUESTA_INSTRUCCION,
    CPU_OBTENER_CONTEXTO,
    MEM_RESPUESTA_CONTEXTO,
    CPU_GUARDAR_CONTEXTO,
    CPU_MEM_ALLOC,
    CPU_MEM_FREE,
    CPU_MEM_LEER,
    CPU_MEM_ESCRIBIR,

    /* Scheduler <-> IO */
    SCHED_IO_SLEEP,
    SCHED_IO_STDIN,
    SCHED_IO_STDOUT,
    IO_FIN_OPERACION,
    /* Kernel Memory <-> Memory Stick */
    MSTICK_LEER,
    MSTICK_ESCRIBIR,
    MSTICK_HANDSHAKE,

    /* Kernel Memory <-> SWAP */
    SWAP_ESCRIBIR_BLOQUE,
    SWAP_LEER_BLOQUE,
    SWAP_HANDSHAKE,

    /* Genéricas */
    RESP_OK,
    RESP_ERROR,
    RESP_PENDIENTE, // respuesta a CPU_MEM_ALLOC: no entraba por fragmentacion, se disparo compactacion, hay que reintentar mas adelante
} t_op_code;

typedef enum {
    MUTEX_CREATE,
    MUTEX_LOCK,
    MUTEX_UNLOCK,
} t_mutex_code;


typedef enum {
    MOTIVO_FIN_QUANTUM,
    MOTIVO_EXIT,
    MOTIVO_SEG_FAULT,
    MOTIVO_PRIORIDAD,
    MOTIVO_COMPACTACION,
    MOTIVO_INSTRUCCION_INVALIDA,
    MOTIVO_MEMORIA_CORRUPTA,
    MOTIVO_CPU_DESCONECTADA
} t_motivo_desalojo;


typedef struct {
    int socket_servidor;
    void* (*handler)(void*);
    } t_args_servidor;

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

/*
typedef struct
{
	int size;
	void* stream;
} t_buffer;


typedef struct
{
	op_code codigo_operacion;
	t_buffer* buffer;
} t_paquete;
*/


int crear_conexion(char* ip, char* puerto);
void enviar_mensaje(char* mensaje, int socket_cliente);
//t_paquete* crear_paquete(void);
//void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio);
//void enviar_paquete(t_paquete* paquete, int socket_cliente);
void liberar_conexion(int socket_cliente);
//void eliminar_paquete(t_paquete* paquete);
int iniciar_servidor(char* puerto);
int esperar_cliente(int socket_servidor);
int recibir_operacion(int socket_cliente);
void* atenderConexiones(void* arg);
char* recibir_string(int socket);
void enviar_string(int socket, char* string);
void* recibir_buffer(int* size, int socket_cliente);
void enviar_buffer(int socket, void* buffer, int tamanio);
void enviar_operacion(int socket, t_op_code codigo);
int realizarHandshake(int socket, t_op_code codigo, t_log* logger);
int recibirHandshake(int socket, t_log* logger);

#endif