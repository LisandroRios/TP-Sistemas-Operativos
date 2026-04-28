#ifndef UTILS_UTILS_H_
#define UTILS_UTILS_H_

#include<stdio.h>
#include<stdlib.h>
#include<signal.h>
#include<unistd.h>
#include<sys/socket.h>
#include<netdb.h>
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
    HANDSHAKE_OK,
    NUEVO_MEMORY_STICK,

    /* Scheduler <-> CPU */
    SCHED_DESPACHAR_PROCESO  = 0,
    CPU_PROCESO_DESALOJADO   = 1,
    CPU_SYSCALL_IO           = 2,
    SCHED_INTERRUPCION_CPU   = 3,

    /* Scheduler <-> Kernel Memory */
    SCHED_CREAR_PROCESO      = 4,
    SCHED_FINALIZAR_PROCESO  = 5,
    MEM_NOTIFICAR_COMPACTACION = 6,
    MEM_FIN_COMPACTACION     = 7,
    MEM_NUEVA_MEMORIA        = 8,
    MEM_MEMORIA_CORRUPTA     = 9,

    /* CPU <-> Kernel Memory */
    CPU_FETCH_INSTRUCCION    = 10,
    MEM_RESPUESTA_INSTRUCCION = 11,
    CPU_OBTENER_CONTEXTO     = 12,
    MEM_RESPUESTA_CONTEXTO   = 13,
    CPU_GUARDAR_CONTEXTO     = 14,
    CPU_MEM_ALLOC            = 15,
    CPU_MEM_FREE             = 16,
    CPU_MEM_LEER             = 17,
    CPU_MEM_ESCRIBIR         = 18,

    /* Scheduler <-> IO */
    SCHED_IO_SLEEP           = 19,
    SCHED_IO_STDIN           = 20,
    SCHED_IO_STDOUT          = 21,
    IO_FIN_OPERACION         = 22,

    /* Kernel Memory <-> Memory Stick */
    MSTICK_LEER              = 23,
    MSTICK_ESCRIBIR          = 24,
    MSTICK_HANDSHAKE         = 25,

    /* Kernel Memory <-> SWAP */
    SWAP_ESCRIBIR_BLOQUE     = 26,
    SWAP_LEER_BLOQUE         = 27,
    SWAP_HANDSHAKE           = 28,

    /* Genéricas */
    RESP_OK                  = 29,
    RESP_ERROR               = 30,
    } t_op_code;

typedef enum {
    MOTIVO_FIN_QUANTUM,
    MOTIVO_EXIT,
    MOTIVO_SEG_FAULT,
} t_motivo_desalojo;


typedef struct {
    int socket_servidor;
    void* (*handler)(void*);
    } t_args_servidor;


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
