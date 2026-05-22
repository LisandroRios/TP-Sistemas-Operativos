#include <utils/utils.h>
#include "kernel_memory.h"
#include <stdio.h>
#include <unistd.h> 

void atender_cpu(int socket) {
    t_op_code operacion; // <-- Cambiado a op_code (el enum grande de utils.h)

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
            log_info(logger, "## PID: %d - Contexto solicitado por CPU", pid);

            // Responder con el contexto (usamos op_code y send directo para no chocar con enviar_operacion)
            t_op_code respuesta = MEM_RESPUESTA_CONTEXTO; 
            send(socket, &respuesta, sizeof(t_op_code), 0);
            enviar_buffer(socket, &(proceso->registros), sizeof(t_registros)); 
            
            // La tabla de segmentos se enviaría aquí si la implementáramos

            break;
            
        }

        case CPU_FETCH_INSTRUCCION: {
            uint32_t pid;
            uint32_t pc;
            
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);
            recv(socket, &pc, sizeof(uint32_t), MSG_WAITALL);

            t_proceso* proceso = buscar_proceso(pid);

            if (proceso == NULL || pc >= (uint32_t)proceso->total_instrucciones) {
                log_error(logger, "## Fetch denegado: PID %d o PC %d fuera de rango", pid, pc);
                t_op_code error_op = RESP_ERROR; 
                send(socket, &error_op, sizeof(t_op_code), 0);
                break;
            }

            pthread_mutex_lock(&mutex_procesos);
            char* instruccion = proceso->instrucciones[pc];
            pthread_mutex_unlock(&mutex_procesos);

            usleep(instruction_delay * 1000);

            log_info(logger, "## PID: %d - Obtener instrucción: %d - Instrucción: %s", pid, pc, instruccion);

            // Usamos op_code y send directamente para no chocar con enviar_operacion
            t_op_code respuesta = MEM_RESPUESTA_INSTRUCCION; 
            send(socket, &respuesta, sizeof(t_op_code), 0);
            enviar_string(socket, instruccion); 
            break;
        }

        case CPU_MEM_LEER: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            int size_buffer;
            void* payload_descarte = recibir_buffer(&size_buffer, socket);
            free(payload_descarte);

            log_info(logger, "## PID: %d - Operacion de lectura (mock OK)", pid);

            t_op_code respuesta = RESP_OK; 
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        case CPU_MEM_ESCRIBIR: {
            uint32_t pid;
            recv(socket, &pid, sizeof(uint32_t), MSG_WAITALL);

            int size_buffer;
            void* payload_descarte = recibir_buffer(&size_buffer, socket);
            free(payload_descarte);

            log_info(logger, "## PID: %d - Operacion de escritura (mock OK)", pid);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        default:
            log_error(logger, "## CPU: Operación desconocida recibida: %d", operacion);
            break;
        }
    }

    close(socket);
}