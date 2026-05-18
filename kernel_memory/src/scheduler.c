#include <utils/utils.h>
#include <kernel_memory.h>
#include <stdio.h>

// ── atender_scheduler ─────────────────────────────────────────────────────────
// Se llama desde handler_cliente cuando el handshake es HANDSHAKE_KERNEL_SCHEDULER.
// Queda en loop atendiendo pedidos del Scheduler hasta que se desconecte.
void atender_scheduler(int socket) {
    op_code operacion;

    while (1) {
        int bytes = recv(socket, &operacion, sizeof(op_code), 0);

        if (bytes <= 0) {
            log_info(logger, "## Scheduler desconectado");
            break;
        }

        switch (operacion) {

        case SCHED_CREAR_PROCESO: {
            // El Scheduler manda: PID (int) + path del archivo (string)
            int pid;
            recv(socket, &pid, sizeof(int), 0);
            char* path = recibir_string(socket);

            crear_proceso(pid, path);
            free(path);

            enviar_operacion(socket, RESP_OK);
            break;
        }

        case SCHED_FINALIZAR_PROCESO: {
            // El Scheduler manda: PID (int)
            int pid;
            recv(socket, &pid, sizeof(int), 0);

            finalizar_proceso(pid);

            // Log obligatorio del enunciado
            log_info(logger, "## PID: %d - Proceso Finalizado", pid);

            enviar_operacion(socket, RESP_OK);
            break;
        }

        case MEM_NUEVA_MEMORIA: {
            // El Scheduler pregunta cuánta memoria libre hay.
            // CK2: respondemos un valor fijo hardcodeado.
            // En CK3 esto va a consultar la memoria real.
            uint32_t memoria_libre = 4096; // mock: 4KB siempre disponibles

            log_info(logger, "## Consulta de memoria libre - Respondiendo: %d bytes", 
                     memoria_libre);

            enviar_operacion(socket, RESP_OK);
            enviar_buffer(socket, &memoria_libre, sizeof(uint32_t));
            break;
        }

        default:
            log_error(logger, "## Scheduler: operacion desconocida %d", operacion);
            break;
        }
    }

    close(socket);
}

t_list* lista_cpus;
pthread_mutex_t mutex_cpus;

typedef struct {
    char* ip;
    char* puerto;
} t_info_memory_stick;

t_list* lista_memory_sticks; 

void notificar_nuevo_memory_stick(char* ip, char* puerto) {
    pthread_mutex_lock(&mutex_cpus);
    for (int i = 0; i < list_size(lista_cpus); i++) {
        int* fd_cpu = list_get(lista_cpus, i);
        enviar_operacion(*fd_cpu, NUEVO_MEMORY_STICK);
        enviar_string(*fd_cpu, ip);
        enviar_string(*fd_cpu, puerto);
    }
    pthread_mutex_unlock(&mutex_cpus);
}