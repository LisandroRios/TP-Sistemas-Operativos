#include <utils/utils.h>
#include "kernel_memory.h"
#include <stdio.h>

void atender_scheduler(int socket) {
    t_op_code operacion; // <-- Cambiado a op_code

    while (1) {
        int bytes = recv(socket, &operacion, sizeof(t_op_code), 0);

        if (bytes <= 0) {
            log_info(logger, "## Scheduler desconectado");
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

            // finalizar_proceso(pid);

            log_info(logger, "## PID: %d - Proceso Finalizado", pid);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            break;
        }

        case MEM_NUEVA_MEMORIA: { 
            uint32_t memoria_libre = 4096; // hardcodeado, se cambia en la proxima entrega

            log_info(logger, "## Consulta de memoria libre - Respondiendo: %d bytes", memoria_libre);

            t_op_code respuesta = RESP_OK;
            send(socket, &respuesta, sizeof(t_op_code), 0);
            send(socket, &memoria_libre, sizeof(uint32_t), 0);
            break;
        }

        default:
            log_error(logger, "## Scheduler: Operación desconocida recibida: %d", operacion);
            break;
        }
    }

    close(socket);
}