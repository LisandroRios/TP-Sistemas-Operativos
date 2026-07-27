#include <utils/utils.h>
#include "kernel_memory.h"
#include <stdio.h>
#include <unistd.h> 

// Función modular para aislar la lógica de ruteo físico
int obtener_socket_ms(uint32_t direccion_fisica, uint32_t* offset_interno, uint32_t* tamanio_disponible) {
    int socket_fd = -1;
    pthread_mutex_lock(&mutex_memory_sticks);

    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_info_memory_stick* ms = list_get(lista_memory_sticks, i);

        // Verificamos si la dirección física cae dentro del rango de este Memory Stick
        if (direccion_fisica >= ms->base_fisica && direccion_fisica < (ms->base_fisica + ms->tamaño)) {
            socket_fd = ms->socket_fd;

            // Calculamos la dirección relativa (desde 0) que espera recibir el Memory Stick
            *offset_interno = direccion_fisica - ms->base_fisica;
            if (tamanio_disponible != NULL) {
                *tamanio_disponible = ms->tamaño - *offset_interno;
            }
            break;
        }
    }

    pthread_mutex_unlock(&mutex_memory_sticks);
    return socket_fd;
}

bool leer_memoria_fisica(uint32_t dir_fisica, uint32_t tamanio, void* out, uint32_t pid) {
    uint32_t restante = tamanio;
    uint32_t dir_actual = dir_fisica;
    uint32_t leido = 0;

    while (restante > 0) {
        uint32_t offset_interno = 0;
        uint32_t disponible_en_stick = 0;
        int socket_ms = obtener_socket_ms(dir_actual, &offset_interno, &disponible_en_stick);

        if (socket_ms == -1) {
            log_error(logger, "## PID: %d - Error: Dirección física %d fuera de los límites de los Memory Sticks", pid, dir_actual);
            return false;
        }

        uint32_t a_leer = restante < disponible_en_stick ? restante : disponible_en_stick;

        t_op_code op = MSTICK_LEER;
        bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
               && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
               && ms_send_check(socket_ms, &a_leer, sizeof(uint32_t))
               && ms_recv_check(socket_ms, (char*)out + leido, a_leer);

        if (!ok) {
            notificar_memoria_corrupta(pid, socket_ms);
            return false;
        }

        dir_actual += a_leer;
        leido      += a_leer;
        restante   -= a_leer;
    }
    return true;
}

bool escribir_memoria_fisica(uint32_t dir_fisica, uint32_t tamanio, const void* datos, uint32_t pid) {
    uint32_t restante = tamanio;
    uint32_t dir_actual = dir_fisica;
    uint32_t escrito = 0;

    while (restante > 0) {
        uint32_t offset_interno = 0;
        uint32_t disponible_en_stick = 0;
        int socket_ms = obtener_socket_ms(dir_actual, &offset_interno, &disponible_en_stick);

        if (socket_ms == -1) {
            log_error(logger, "## PID: %d - Error: Dirección física %d fuera de los límites de los Memory Sticks", pid, dir_actual);
            return false;
        }

        uint32_t a_escribir = restante < disponible_en_stick ? restante : disponible_en_stick;

        t_op_code op = MSTICK_ESCRIBIR;
        t_op_code respuesta_ms;
        bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
               && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
               && ms_send_check(socket_ms, &a_escribir, sizeof(uint32_t))
               && ms_send_check(socket_ms, (const char*)datos + escrito, a_escribir)
               && ms_recv_check(socket_ms, &respuesta_ms, sizeof(t_op_code))
               && respuesta_ms == RESP_OK;

        if (!ok) {
            notificar_memoria_corrupta(pid, socket_ms);
            return false;
        }

        dir_actual += a_escribir;
        escrito    += a_escribir;
        restante   -= a_escribir;
    }
    return true;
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

            void* datos_leidos = malloc(tamaño_a_leer);
            bool ok = leer_memoria_fisica(dir_fisica, tamaño_a_leer, datos_leidos, pid);

            if (ok) {
                log_info(logger, "## PID: %d - Acción: LEER - Dirección Física: %d - Tamaño: %d", pid, dir_fisica, tamaño_a_leer);

                // Redirigimos la data final hacia la CPU
                t_op_code respuesta = RESP_OK;
                send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
                enviar_buffer(socket, datos_leidos, tamaño_a_leer);
            } else {
                t_op_code error = RESP_ERROR;
                send(socket, &error, sizeof(t_op_code), MSG_NOSIGNAL);
            }
            free(datos_leidos);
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

            bool ok = escribir_memoria_fisica(dir_fisica, tamaño_a_escribir, datos_a_escribir, pid);

            if (ok) {
                log_info(logger, "## PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Tamaño: %d", pid, dir_fisica, tamaño_a_escribir);

                // Le avisamos a la CPU que la escritura fue un éxito
                t_op_code respuesta = RESP_OK;
                send(socket, &respuesta, sizeof(t_op_code), MSG_NOSIGNAL);
            } else {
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