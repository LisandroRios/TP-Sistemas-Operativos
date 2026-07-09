#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <utils/utils.h>


#include "main.h"
#include "manejoDeCpu.h"
#include "manejoDeIO.h"
#include "planificador.h"
#include "semaforos.h"
#include "manejoDeKM.h"

void* manejarConexionIO(int socketCliente) {
    t_op_code tipoIO;
    recv(socketCliente, &tipoIO, sizeof(t_op_code), MSG_WAITALL); // recibimos el tipo de IO
    log_info(logger, "## Modulo IO conectado");

    static uint32_t IOId = 0;
    pthread_mutex_lock(&mutexIOId);
    uint32_t miId = IOId++;
    pthread_mutex_unlock(&mutexIOId);

    // Creamos el struct de IO y le asignamos los valores correspondientes
    t_modulo_io* moduloIO = malloc(sizeof(t_modulo_io));
    moduloIO->id      = miId;
    moduloIO->socket  = socketCliente;
    moduloIO->tipo    = tipoIO;
    moduloIO->cola    = queue_create();
    moduloIO->ocupado = false;

    pthread_mutex_lock(&mutexModulosIO); // Lo agregamos que sino falla todo 
    list_add(listaIO, moduloIO);
    pthread_mutex_unlock(&mutexModulosIO);

    // Recibimos cuando un proceso termina su IO y lo mandamos a ready
    t_op_code codigoFinIo = IO_FIN_OPERACION;
    while(recv(socketCliente, &codigoFinIo, sizeof(t_op_code), MSG_WAITALL)) {
        manejarFinIO(socketCliente);
    }

    return 0;
}

void manejarFinIO(int socketIO) {
    uint32_t pid;
    recv(socketIO, &pid, sizeof(uint32_t), MSG_WAITALL);

    t_pcb* pcb = buscarPcb(pid);

    // Si el proceso estaba bloqueado por STDIN, le debe mandar el buffer a kernelMemory
    // Si era SLEEP o STDOUT solo tiene que ponerlos en ready nuevamente
    if(strcmp(pcb->blockedBy, "STDIN") == 0) {
        int tamanio;
        void* bytes = recibir_buffer(&tamanio, socketIO);

        pthread_mutex_lock(&mutexSocketKM);
        t_op_code codigoOp = CPU_MEM_ESCRIBIR;
        send(socketKernelMemory, &codigoOp, sizeof(t_op_code), 0);
        send(socketKernelMemory, &pid, sizeof(uint32_t), 0);
        send(socketKernelMemory, &pcb->dirLogica, sizeof(uint32_t), 0);
        enviar_buffer(socketKernelMemory, bytes, tamanio);
        pthread_mutex_unlock(&mutexSocketKM);
        free(bytes);
    } 

    // Pasamos proceso a ready
    pcb->estado = READY;
    pcb->blockedBy = NULL;
    log_info(logger, "## (%d) finalizó IO y pasa a READY / SUSP. READY", pid);

    pcb->blockedBy = NULL;
    log_info(logger, "## (%d) finalizó IO", pid);
    encolarEnReady(pcb);

    // Vemos si algun otro proceso esta esperando ese IO
    t_modulo_io* modulo = buscarModuloPorSocket(socketIO);
    
    if(!queue_is_empty(modulo->cola)) {
        t_pedido_io* siguiente  = queue_pop(modulo->cola);
        t_pcb* pcbSiguiente     = siguiente->pcb;

        switch(modulo->tipo) {
            case SCHED_IO_SLEEP:
                enviar_operacion(modulo->socket, SCHED_IO_SLEEP);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                send(modulo->socket, &siguiente->tiempo, sizeof(uint32_t), 0);
                break;
            case SCHED_IO_STDIN:
                enviar_operacion(modulo->socket, SCHED_IO_STDIN);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                send(modulo->socket, &siguiente->tamanio, sizeof(uint32_t), 0);
                break;
            case SCHED_IO_STDOUT: {
                // Repite logica con la syscallIO, podria abstraerse la comunicacion a una funcion
                pthread_mutex_lock(&mutexSocketKM);
                t_op_code codigoOp = SCHED_MEM_LEER;
                send(socketKernelMemory, &codigoOp, sizeof(t_op_code), 0);
                send(socketKernelMemory, &pcbSiguiente->pid, sizeof(uint32_t),  0);
                send(socketKernelMemory, &pcbSiguiente->dirLogica, sizeof(uint32_t),  0);
                send(socketKernelMemory, &siguiente->tamanio, sizeof(uint32_t),  0);

                int size;
                void* datos = recibir_buffer(&size, socketKernelMemory);
                pthread_mutex_unlock(&mutexSocketKM);
                enviar_operacion(modulo->socket, SCHED_IO_STDOUT);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), 0);
                enviar_buffer(modulo->socket, datos, size);
                free(datos);
                break;
            }
            default:
                log_error(logger, "## Tipo de IO desconocido: %d", modulo->tipo);
                break;
        }
        free(siguiente);
    }
    else {
        modulo->ocupado = false;
    }
}

t_modulo_io* buscarModuloPorSocket(int socketIO) {
    pthread_mutex_lock(&mutexModulosIO);

    t_modulo_io* resultado = NULL;
    for(int i = 0; i < list_size(listaIO); i++) {
        t_modulo_io* modulo = list_get(listaIO, i);

        if(modulo->socket == socketIO) {
            resultado = modulo;
            break;
        }
    }
    
    pthread_mutex_unlock(&mutexModulosIO);
    return resultado;
}

t_modulo_io* buscarModulo(t_op_code tipo) {
    pthread_mutex_lock(&mutexModulosIO);
    for(int i=0; i < list_size(listaIO); i++){
        t_modulo_io* modulo = list_get(listaIO, i);
        if(modulo->tipo == tipo){
            pthread_mutex_unlock(&mutexModulosIO);
            return modulo;
        }
    }
    pthread_mutex_unlock(&mutexModulosIO);
    return NULL;
}