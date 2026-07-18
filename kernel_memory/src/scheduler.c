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
                t_resultado_alloc resultado = crear_segmento(p, id_segmento, tam);
                t_op_code respuesta = (resultado == ALLOC_OK) ? RESP_OK
                                     : (resultado == ALLOC_PENDIENTE) ? RESP_PENDIENTE
                                     : RESP_ERROR;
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

        case SCHED_MEM_LEER: {
            uint32_t pid;
            uint32_t dir_logica;
            uint32_t tamanio;
            recv(socket, &pid,        sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &dir_logica, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &tamanio,    sizeof(uint32_t), MSG_WAITALL);

           // Buscar el proceso para traducir dirección lógica a física
            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL) {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                break;
        }

            // Traducir dirección lógica a física usando la tabla de segmentos
            uint32_t num_segmento   = dir_logica / segment_max_size;
            uint32_t desplazamiento = dir_logica % segment_max_size;

            t_segmento* seg = NULL;
            for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
                t_segmento* s = list_get(proceso->tabla_segmentos, i);
                if((uint32_t)s->id == num_segmento) {
                    seg = s;
                    break;
                }
            }

            if(seg == NULL) {
                log_error(logger, "## PID: %d - Segmento %d no encontrado", pid, num_segmento);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                break;
            }

            void* datos = malloc(tamanio);

            // seg->base solo es una dirección física si el segmento está en
            // RAM: si el proceso está suspendido hay que ir a buscarlo a
            // SWAP (ver comentario de t_segmento.enSwap).
            if (seg->enSwap) {
                if (!leer_segmento_swap(proceso, seg, desplazamiento, tamanio, datos)) {
                    t_op_code respuesta = RESP_ERROR;
                    send(socket, &respuesta, sizeof(t_op_code), 0);
                    free(datos);
                    break;
                }
                log_info(logger, "## PID: %d - Lectura (SWAP) - Tamaño: %d", pid, tamanio);
                enviar_buffer(socket, datos, tamanio);
                free(datos);
                break;
            }

            uint32_t dir_fisica = seg->base + desplazamiento;

            // Buscar el MS y leer
            uint32_t offset_interno = 0;
            int socket_ms = obtener_socket_ms(dir_fisica, &offset_interno);

            if(socket_ms == -1) {
                log_error(logger, "## PID: %d - No se encontró MS para dirección %d", pid, dir_fisica);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            t_op_code op_ms = MSTICK_LEER;
            bool ok = ms_send_check(socket_ms, &op_ms, sizeof(t_op_code))
                   && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
                   && ms_send_check(socket_ms, &tamanio,        sizeof(uint32_t))
                   && ms_recv_check(socket_ms, datos, tamanio);

            if (!ok) {
                notificar_memoria_corrupta(pid, socket_ms);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            log_info(logger, "## PID: %d - Lectura - Dir. Física: %d - Tamaño: %d", pid, dir_fisica, tamanio);

            enviar_buffer(socket, datos, tamanio);
            free(datos);
            break;
        }
        
        case SCHED_MEM_ESCRIBIR: {
            uint32_t pid;
            uint32_t dir_logica;
            recv(socket, &pid,        sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &dir_logica, sizeof(uint32_t), MSG_WAITALL);

            int tamanio;
            void* datos = recibir_buffer(&tamanio, socket);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL) {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            uint32_t num_segmento   = dir_logica / segment_max_size;
            uint32_t desplazamiento = dir_logica % segment_max_size;

            t_segmento* seg = NULL;
            for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
                t_segmento* s = list_get(proceso->tabla_segmentos, i);
                if((uint32_t)s->id == num_segmento) {
                    seg = s;
                    break;
                }
            }

            if(seg == NULL) {
                log_error(logger, "## PID: %d - Segmento %d no encontrado", pid, num_segmento);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            // Idem lectura: si el segmento está suspendido, escribir contra
            // SWAP en vez de interpretar seg->base como dirección física.
            if (seg->enSwap) {
                if (!escribir_segmento_swap(proceso, seg, desplazamiento, tamanio, datos)) {
                    t_op_code respuesta = RESP_ERROR;
                    send(socket, &respuesta, sizeof(t_op_code), 0);
                    free(datos);
                    break;
                }
                log_info(logger, "## PID: %d - Escritura (SWAP) - Tamaño: %d", pid, tamanio);
                t_op_code respuesta = RESP_OK;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            uint32_t dir_fisica = seg->base + desplazamiento;

            uint32_t offset_interno = 0;
            int socket_ms = obtener_socket_ms(dir_fisica, &offset_interno);

            if(socket_ms == -1) {
                log_error(logger, "## PID: %d - No se encontró MS para dirección %d", pid, dir_fisica);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            t_op_code op_ms = MSTICK_ESCRIBIR;
            t_op_code confirmacion;
            bool ok = ms_send_check(socket_ms, &op_ms, sizeof(t_op_code))
                   && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
                   && ms_send_check(socket_ms, &tamanio,        sizeof(uint32_t))
                   && ms_send_check(socket_ms, datos,           tamanio)
                   && ms_recv_check(socket_ms, &confirmacion, sizeof(t_op_code))
                   && confirmacion == RESP_OK;

            if (!ok) {
                notificar_memoria_corrupta(pid, socket_ms);
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                free(datos);
                break;
            }

            log_info(logger, "## PID: %d - Escritura - Dir. Física: %d - Tamaño: %d", pid, dir_fisica, tamanio);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            free(datos);
            break;
        }
        case SCHED_SUSPENDER_PROCESO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL) {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                break;
            }

            suspender_proceso(proceso);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        case SCHED_DESSUSPENDER_PROCESO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL) {
                t_op_code respuesta = RESP_ERROR;
                send(socket, &respuesta, sizeof(t_op_code), 0);
                break;
            }

            dessuspender_proceso(proceso);

            t_op_code respuesta = RESP_OK;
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