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
    moduloIO->pcbEnCurso = NULL;

    pthread_mutex_lock(&mutexModulosIO); // Lo agregamos que sino falla todo 
    list_add(listaIO, moduloIO);
    pthread_mutex_unlock(&mutexModulosIO);

    // Recibimos cuando un proceso termina su IO y lo mandamos a ready
    t_op_code codigoFinIo = IO_FIN_OPERACION;
    while(recv(socketCliente, &codigoFinIo, sizeof(t_op_code), MSG_WAITALL)) {
        manejarFinIO(socketCliente);
    }

    log_warning(logger, "## Modulo IO desconectado (tipo %d)", moduloIO->tipo);

    pthread_mutex_lock(&mutexModulosIO);
    for(int i = 0; i < list_size(listaIO); i++) {
        if(list_get(listaIO, i) == moduloIO) {
            list_remove(listaIO, i);
            break;
        }
    }
    pthread_mutex_unlock(&mutexModulosIO);

    // El modulo era irrecuperable: nadie va a volver a atender ni al proceso
    // que estaba en curso ni a los que esperaban en su cola. Mismo criterio
    // que la desconexion de una CPU o un Memory Stick: finalizar limpio en
    // vez de dejarlos bloqueados para siempre.
    if(moduloIO->pcbEnCurso != NULL) {
        t_pcb* pcb = moduloIO->pcbEnCurso;
        free(pcb->blockedBy);
        pcb->blockedBy = NULL;
        finalizarProceso(pcb, "IO_DESCONECTADO");
    }

    while(!queue_is_empty(moduloIO->cola)) {
        t_pedido_io* pedido = queue_pop(moduloIO->cola);
        free(pedido->pcb->blockedBy);
        pedido->pcb->blockedBy = NULL;
        finalizarProceso(pedido->pcb, "IO_DESCONECTADO");
        free(pedido);
    }

    queue_destroy(moduloIO->cola);
    free(moduloIO);

    return 0;
}

void manejarFinIO(int socketIO) {
    uint32_t pid;
    recv(socketIO, &pid, sizeof(uint32_t), MSG_WAITALL);
    log_debug(logger, "## [DEBUG] Fin de IO recibido - pid=%d", pid);

    t_pcb* pcb = buscarPcb(pid);

    if (pcb == NULL) {
        log_error(logger, "## Fin de IO recibido para un PID inexistente (%d), se ignora la transicion", pid);
    } else {
        // Si el proceso estaba bloqueado por STDIN, le debe mandar el buffer a kernelMemory
        // Si era SLEEP o STDOUT solo tiene que ponerlos en ready nuevamente
        if(strcmp(pcb->blockedBy, "STDIN") == 0) {
            int tamanio;
            void* bytes = recibir_buffer(&tamanio, socketIO);

            pthread_mutex_lock(&mutexSocketKM);
            t_op_code codigoOp = SCHED_MEM_ESCRIBIR;
            send(socketKernelMemory, &codigoOp, sizeof(t_op_code), 0);
            send(socketKernelMemory, &pid, sizeof(uint32_t), 0);
            send(socketKernelMemory, &pcb->dirLogica, sizeof(uint32_t), 0);
            enviar_buffer(socketKernelMemory, bytes, tamanio);

            t_op_code respuesta_km;
            recv(socketKernelMemory, &respuesta_km, sizeof(t_op_code), MSG_WAITALL);
            if (respuesta_km != RESP_OK) {
                log_error(logger, "## (%d) KM no pudo escribir el contenido de STDIN (resp: %d)", pid, respuesta_km);
            }
            pthread_mutex_unlock(&mutexSocketKM);
            free(bytes);
        }

        // Chequeamos bajo lock si mientras tanto el timer de suspension ya lo
        // paso a SUSPBLOCK (misma carrera que puede darse con el timer).
        pthread_mutex_lock(&mutexListaPcbs);
        bool estabaSuspendido = (pcb->estado == SUSPBLOCK);
        pcb->estado = estabaSuspendido ? SUSPREADY : READY;
        pthread_mutex_unlock(&mutexListaPcbs);

        free(pcb->blockedBy);
        pcb->blockedBy = NULL;
        log_info(logger, "## (%d) finalizó IO y pasa a READY / SUSP. READY", pid);

        if(estabaSuspendido) {
            log_info(logger, "## (%d) Pasa del estado SUSPBLOCK al estado SUSPREADY", pid);
            // Probamos desuspenderlo ya mismo contra la memoria actual (ver
            // comentario de intentarDesuspenderUno). Si no entra, queda en
            // SUSP. READY esperando el próximo aviso de memoria nueva.
            // DEBUG-RACE: marcar este call site (fin de IO) para distinguirlo
            // del batch de intentarDesuspenderProcesos en el log.
            log_debug(logger, "## [DEBUG-RACE] (%d) llamando intentarDesuspenderUno desde manejarFinIO - hilo=%lu",
                      pid, (unsigned long)pthread_self());
            intentarDesuspenderUno(pcb);
        } else {
            cancelarTimerSuspension(pid);
            encolarEnReady(pcb);
        }
    }

    // Vemos si algun otro proceso esta esperando ese IO (corre siempre, haya o no pcb)
    t_modulo_io* modulo = buscarModuloPorSocket(socketIO);
    if (modulo == NULL) {
        log_error(logger, "## No se encontro el modulo IO para el socket %d", socketIO);
        return;
    }

    if(!queue_is_empty(modulo->cola)) {
        t_pedido_io* siguiente  = queue_pop(modulo->cola);
        t_pcb* pcbSiguiente     = siguiente->pcb;
        modulo->pcbEnCurso      = pcbSiguiente;

        switch(modulo->tipo) {
            case SCHED_IO_SLEEP:
                enviar_operacion(modulo->socket, SCHED_IO_SLEEP);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), MSG_NOSIGNAL);
                send(modulo->socket, &siguiente->tiempo, sizeof(uint32_t), MSG_NOSIGNAL);
                break;
            case SCHED_IO_STDIN:
                enviar_operacion(modulo->socket, SCHED_IO_STDIN);
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), MSG_NOSIGNAL);
                send(modulo->socket, &siguiente->tamanio, sizeof(uint32_t), MSG_NOSIGNAL);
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
                send(modulo->socket, &pcbSiguiente->pid, sizeof(uint32_t), MSG_NOSIGNAL);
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
        modulo->pcbEnCurso = NULL;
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