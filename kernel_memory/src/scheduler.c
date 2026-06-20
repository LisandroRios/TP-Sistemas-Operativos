#include <utils/utils.h>
#include "kernel_memory.h"
#include <stdio.h>

void atender_scheduler(int socket) {
    t_op_code operacion; 

    while (1) {
        int bytes = recv(socket, &operacion, sizeof(t_op_code), 0);

        if (bytes <= 0) {
            log_info(logger, "## Scheduler desconectado");
            // agregar antes del break:
            pthread_mutex_lock(&mutex_procesos);
            while (!list_is_empty(lista_procesos)) {
                t_proceso* p = list_get(lista_procesos, 0);
                uint32_t pid = p->pid;
                pthread_mutex_unlock(&mutex_procesos);
                finalizar_proceso(pid);
                pthread_mutex_lock(&mutex_procesos);
            }
            pthread_mutex_unlock(&mutex_procesos);
            break;
        }

        switch (operacion) {

        case SCHED_CREAR_PROCESO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);
            char* path = recibir_string(socket);

            crear_proceso(pid, path);
            free(path);

            t_op_code respuesta = RESP_OK; 
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        case SCHED_FINALIZAR_PROCESO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            // Llamada descomentada para evitar Memory Leaks
            finalizar_proceso(pid);

            log_info(logger, "## PID: %d - Proceso Finalizado", pid);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        // El Scheduler usa esto para saber el total real de espacio libre
        case MEM_NUEVA_MEMORIA: { 
            uint32_t memoria_libre = 0;
            
            pthread_mutex_lock(&mutex_memoria);
            for (int i = 0; i < list_size(lista_huecos_libres); i++) {
                t_hueco* h = list_get(lista_huecos_libres, i);
                memoria_libre += h->tamaño;
            }
            pthread_mutex_unlock(&mutex_memoria);

            log_info(logger, "## Consulta de memoria libre - Respondiendo: %d bytes", memoria_libre);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            send(socket, &memoria_libre, sizeof(uint32_t), 0);
            break;
        }

        // NUEVO: Petición de creación de segmento ruteada desde el Scheduler
        case CPU_MEM_ALLOC: {
            uint32_t pid;
            int id_segmento;
            uint32_t tam;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &id_segmento, sizeof(int), MSG_WAITALL);
            recv(socket, &tam, sizeof(uint32_t), MSG_WAITALL);

            t_proceso* p = buscar_proceso(pid);
            if (p != NULL) {
                // Llamamos a la función modular de memoria.c
                bool ok = crear_segmento(p, id_segmento, tam);
                t_op_code respuesta = ok ? RESP_OK : RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
            } else {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
            }
            break;
        }

        // NUEVO: Petición de liberación ruteada desde el Scheduler
        case CPU_MEM_FREE: {
            uint32_t pid;
            int id_segmento;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &id_segmento, sizeof(int), MSG_WAITALL);

            t_proceso* p = buscar_proceso(pid);
            if (p != NULL) {
                eliminar_segmento(p, id_segmento);
                t_op_code respuesta = RESP_OK;
                send(socket, &respuesta, sizeof(t_op_code), 0);
            } else {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
            }
            break;
        }

        // NUEVO: Coordinación de Compactación
        case MEM_NOTIFICAR_COMPACTACION: {
            log_info(logger, "## Scheduler solicitó compactación");
            
            pthread_mutex_lock(&mutex_memoria);
            compactar_memoria();
            pthread_mutex_unlock(&mutex_memoria);

            // Avisamos al Scheduler que ya puede reanudar la ejecución
            t_op_code respuesta = MEM_FIN_COMPACTACION;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        default:
            log_error(logger, "## Scheduler: Operación desconocida recibida: %d", operacion);
            break;
        }
    }

    close(socket);
}