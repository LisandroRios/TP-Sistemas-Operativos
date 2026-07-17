#include <utils/utils.h>
#include "kernel_memory.h"
#include <stdio.h>
#include <unistd.h> 

// Función modular para aislar la lógica de ruteo físico
int obtener_socket_ms(uint32_t direccion_fisica, uint32_t* offset_interno) {
    int socket_fd = -1;
    pthread_mutex_lock(&mutex_memory_sticks);
    
    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
        
        // Verificamos si la dirección física cae dentro del rango de este Memory Stick
        if (direccion_fisica >= ms->base_fisica && direccion_fisica < (ms->base_fisica + ms->tamaño)) {
            socket_fd = ms->socket_fd;
            
            // Calculamos la dirección relativa (desde 0) que espera recibir el Memory Stick
            *offset_interno = direccion_fisica - ms->base_fisica; 
            break;
        }
    }
    
    pthread_mutex_unlock(&mutex_memory_sticks);
    return socket_fd;
}

void atender_cpu(int socket) {
    t_op_code operacion;

    while (1) {
        int bytes = recv(socket, &operacion, sizeof(t_op_code), 0);

        if (bytes <= 0) {
            log_info(logger, "## CPU desconectada");
            break;
        }

        switch (operacion) {

        case CPU_OBTENER_CONTEXTO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL) {
                t_op_code error = RESP_ERROR;
                send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
                break;
            }
            log_info(logger, "## PID: %d - Contexto solicitado por CPU", pid);

            t_op_code respuesta = MEM_RESPUESTA_CONTEXTO; 
            send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
            enviar_buffer(socket, &(proceso->registros), sizeof(t_registros)); 
             pthread_mutex_lock(&mutex_procesos);
            int cant_segmentos = list_size(proceso->tabla_segmentos);
            send(socket, &cant_segmentos, sizeof(int), MSG_NOSIGNAL);
            for(int i = 0; i < cant_segmentos; i++) {
                t_segmento* seg = list_get(proceso->tabla_segmentos, i);
                enviar_buffer(socket, seg, sizeof(t_segmento));
            }
            pthread_mutex_unlock(&mutex_procesos);
            break;
        }

        case CPU_FETCH_INSTRUCCION: {
            uint32_t pid;
            uint32_t pc;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &pc, sizeof(uint32_t), MSG_WAITALL);

            // Cumplimos con el retardo obligatorio del archivo de configuración
            usleep(instruction_delay * 1000);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso == NULL || pc >= proceso->total_instrucciones) {
                t_op_code error = RESP_ERROR;
                send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
                break;
            }

            char* instruccion = proceso->instrucciones[pc];
            log_info(logger, "## PID: %d - Obtener instrucción: %d - Instrucción: %s", pid, pc, instruccion);

            t_op_code respuesta = MEM_RESPUESTA_INSTRUCCION; 
            send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
            enviar_string(socket, instruccion); 
            break;
        }

        // LECTURA REAL RUTEADA
        case CPU_MEM_LEER: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            int size_buffer;
            void* payload = recibir_buffer(&size_buffer, socket);
            
            // Desempaquetamos los parámetros que envió la CPU
            uint32_t dir_fisica;
            uint32_t tamaño_a_leer;
            memcpy(&dir_fisica, payload, sizeof(uint32_t));
            memcpy(&tamaño_a_leer, payload + sizeof(uint32_t), sizeof(uint32_t));
            free(payload);

            uint32_t offset_interno = 0;
            int socket_ms = obtener_socket_ms(dir_fisica, &offset_interno);

            if (socket_ms != -1) {
                // 1. Reenviamos la orden al MS correspondiente
                t_op_code op = MSTICK_LEER;
                void* datos_leidos = malloc(tamaño_a_leer);

                bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
                       && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
                       && ms_send_check(socket_ms, &tamaño_a_leer, sizeof(uint32_t))
                       && ms_recv_check(socket_ms, datos_leidos, tamaño_a_leer);

                if (ok) {
                    log_info(logger, "## PID: %d - Acción: LEER - Dirección Física: %d - Tamaño: %d", pid, dir_fisica, tamaño_a_leer);

                    // Redirigimos la data final hacia la CPU
                    t_op_code respuesta = RESP_OK;
                    send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
                    enviar_buffer(socket, datos_leidos, tamaño_a_leer);
                } else {
                    // El Memory Stick se cayó a mitad de la lectura: el proceso pierde sus datos.
                    notificar_memoria_corrupta(pid, socket_ms);
                    t_op_code error = RESP_ERROR;
                    send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
                }
                free(datos_leidos);
            } else {
                log_error(logger, "## PID: %d - Error: Dirección física %d fuera de los límites de los Memory Sticks", pid, dir_fisica);
                t_op_code error = RESP_ERROR;
                send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
            }
            break;
        }

        // ESCRITURA REAL RUTEADA
        case CPU_MEM_ESCRIBIR: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            int size_buffer;
            void* payload = recibir_buffer(&size_buffer, socket);
            
            // Desempaquetamos dirección, tamaño y los datos a escribir
            uint32_t dir_fisica;
            uint32_t tamaño_a_escribir;
            memcpy(&dir_fisica, payload, sizeof(uint32_t));
            memcpy(&tamaño_a_escribir, payload + sizeof(uint32_t), sizeof(uint32_t));
            
            void* datos_a_escribir = malloc(tamaño_a_escribir);
            memcpy(datos_a_escribir, payload + (sizeof(uint32_t) * 2), tamaño_a_escribir);
            free(payload);

            uint32_t offset_interno = 0;
            int socket_ms = obtener_socket_ms(dir_fisica, &offset_interno);

            if (socket_ms != -1) {
                // 1. Reenviamos la orden y la data al MS
                t_op_code op = MSTICK_ESCRIBIR;
                t_op_code respuesta_ms;

                bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
                       && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
                       && ms_send_check(socket_ms, &tamaño_a_escribir, sizeof(uint32_t))
                       && ms_send_check(socket_ms, datos_a_escribir, tamaño_a_escribir)
                       && ms_recv_check(socket_ms, &respuesta_ms, sizeof(t_op_code))
                       && respuesta_ms == RESP_OK;

                if (ok) {
                    log_info(logger, "## PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Tamaño: %d", pid, dir_fisica, tamaño_a_escribir);

                    // Le avisamos a la CPU que la escritura fue un éxito
                    t_op_code respuesta = RESP_OK;
                    send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
                } else {
                    // El Memory Stick se cayó a mitad de la escritura: el proceso pierde sus datos.
                    notificar_memoria_corrupta(pid, socket_ms);
                    t_op_code error = RESP_ERROR;
                    send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
                }
            } else {
                log_error(logger, "## PID: %d - Error: Dirección física %d fuera de los límites de los Memory Sticks", pid, dir_fisica);
                t_op_code error = RESP_ERROR;
                send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
            }
            
            free(datos_a_escribir);
            break;
        }
        case CPU_GUARDAR_CONTEXTO: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            int size_buffer;
            void* buffer = recibir_buffer(&size_buffer, socket);

            t_proceso* proceso = buscar_proceso(pid);
            if(proceso != NULL) {
                pthread_mutex_lock(&mutex_procesos);
                memcpy(&(proceso->registros), buffer, sizeof(t_registros));
                pthread_mutex_unlock(&mutex_procesos);
                log_info(logger, "## PID: %d - Contexto guardado correctamente", pid);
            } else {
                log_error(logger, "Error al guardar contexto: PID %d no encontrado", pid);
            }

            free(buffer);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
            break;
        }

        default:
            log_error(logger, "## CPU: Operación desconocida recibida: %d", operacion);
            break;
        }
    }

    close(socket);
}