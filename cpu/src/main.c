#include <utils/utils.h>
#include <cpu.h>
#include <instrucciones.h>
#include <mmu.h>
#include <commons/string.h>

int tam_max_segmento;

int main(int argc, char* argv[]) {

    if (argc < 3) {
        fprintf(stderr, "Uso: %s [PATH_CONFIG] [IDENTIFICADOR]\n", argv[0]);
        return 1;
    }

    inicializar_cpu(argv[1], argv[2]);
    log_info(logger_cpu, "CPU %s Iniciada correctamente", cpu_id); 
    conectar_servidores();

    tam_max_segmento = config_get_int_value(config_cpu, "TAM_MAX_SEGMENTO");
    if (tam_max_segmento == 0) {
        log_error(logger_cpu, "El tamaño máximo del segmento es 0. Terminando CPU.");
        return 1;
    }

    //recibo el proceso a ejecutar del scheduler.
    while (1) {
        log_info(logger_cpu, "CPU %s: esperando proceso del Kernel Scheduler...", cpu_id);

        // 1) Recibir operación del Scheduler por el socket de dispatch
        t_op_code op;
        int n = recv(fd_kernel_dispatch, &op, sizeof(t_op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "Se perdió la conexión con el Kernel Scheduler. Terminando CPU.");
            break;
        }

        if (op != SCHED_DESPACHAR_PROCESO) {
            // Puede ser una interrupción que llegó mientras esperábamos proceso
            if (op == SCHED_INTERRUPCION_CPU) {
                uint32_t pid_ignorado, motivo_ignorado;
                recv(fd_kernel_dispatch, &pid_ignorado, sizeof(uint32_t), MSG_WAITALL);
                recv(fd_kernel_dispatch, &motivo_ignorado, sizeof(uint32_t), MSG_WAITALL);
                log_info(logger_cpu, "CPU %s: interrupción descartada (sin proceso activo)", cpu_id);
            } else {
                log_warning(logger_cpu, "CPU %s: operación inesperada del Scheduler: %d", cpu_id, op);
            }
            continue;
        }

        // 2) Recibir el PID del proceso a ejecutar
        uint32_t pid;
        recv(fd_kernel_dispatch, &pid, sizeof(uint32_t), MSG_WAITALL);
        log_info(logger_cpu, "CPU %s: proceso PID %d recibido del Scheduler.", cpu_id, (int)pid);

        // 3) Pido contexto de ejecución a KM
        t_contexto* contexto = malloc(sizeof(t_contexto));
        contexto->pid = (int)pid;
        contexto->tabla_segmentos = list_create(); // la tabla se llenará cuando KM la envíe

        enviar_operacion(fd_memoria, CPU_OBTENER_CONTEXTO);
        send(fd_memoria, &(contexto->pid), sizeof(int), 0);

        t_op_code respuesta_km = recibir_opcode_km();
        if (respuesta_km == MEM_RESPUESTA_CONTEXTO) {
            // 1) Recibir registros
            int size;
            void* buffer = recibir_buffer(&size, fd_memoria);
            memcpy(&(contexto->registros), buffer, sizeof(t_registros));
            free(buffer);
            // TODO: ver si desde KM lo recibimos así, con ellos.
            // 2) Recibir tabla de segmentos
            uint32_t cant_segmentos;
            recv(fd_memoria, &cant_segmentos, sizeof(uint32_t), MSG_WAITALL);
            for (uint32_t i = 0; i < cant_segmentos; i++) {
                int seg_size;
                void* seg_buf = recibir_buffer(&seg_size, fd_memoria);
                t_segmento* seg = malloc(sizeof(t_segmento));
                memcpy(seg, seg_buf, sizeof(t_segmento));
                free(seg_buf);
                list_add(contexto->tabla_segmentos, seg);
            }

            log_info(logger_cpu, "CPU %s: contexto del PID %d obtenido de Kernel Memory (%d segmentos).",
                     cpu_id, (int)pid, (int)cant_segmentos);
        } else {
            log_error(logger_cpu, "CPU %s: error al obtener contexto del PID %d (resp KM: %d).",
                      cpu_id, (int)pid, respuesta_km);
            list_destroy_and_destroy_elements(contexto->tabla_segmentos, free);
            free(contexto);
            continue;
        }

        // 4) Ejecutar el ciclo de instrucción hasta que el proceso se desaloje o termine
        ciclo_de_instruccion(contexto);

        // 5) Liberar recursos del contexto
        list_destroy_and_destroy_elements(contexto->tabla_segmentos, free);
        free(contexto);

        log_info(logger_cpu, "CPU %s: proceso PID %d finalizado o desalojado.", cpu_id, (int)pid);
    }

    return 0;
}