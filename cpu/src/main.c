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

    // ── Inicialización ──────────────────────────────────────────────────────
    inicializar_cpu(argv[1], argv[2]);
    log_info(logger_cpu, "CPU %s Iniciada correctamente", cpu_id); //acá necesito mandar el handshake para q el kernel sepa que cpu es. de momento lo dejo asi.

    // ── Conexiones ──────────────────────────────────────────────────────────
    conectar_servidores();
    tam_max_segmento = config_get_int_value(config_cpu, "TAM_MAX_SEGMENTO");

    // ── Nota sobre Memory Sticks ────────────────────────────────────────────
    // KM puede notificarnos NUEVO_MEMORY_STICK en cualquier momento usando el mismo
    // socket fd_memoria. Para evitar una condición de carrera con el ciclo de
    // instrucciones, NO se usa un hilo separado: recibir_opcode_km() maneja
    // NUEVO_MEMORY_STICK inline cada vez que lee del socket de KM.

    // ── Nota sobre interrupciones ───────────────────────────────────────────
    // El Scheduler usa el MISMO socket (fd_kernel_dispatch) para dispatch e interrupciones.
    // El check se hace al final de cada ciclo via hay_interrupcion() + mutex.
    // Si el grupo decide sockets separados, descomentar:
    //   pthread_t thread_interrupt;
    //   pthread_create(&thread_interrupt, NULL, hilo_escucha_interrupciones, &fd_kernel_interrupt);
    //   pthread_detach(thread_interrupt);


    // ── Ciclo principal: esperar proceso del Scheduler y ejecutarlo ─────────
    while (1) {
        log_info(logger_cpu, "CPU %s: esperando proceso del Kernel Scheduler...", cpu_id);

        // 1) Recibir operación del Scheduler por el socket de dispatch
        op_code op;
        int n = recv(fd_kernel_dispatch, &op, sizeof(op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "Se perdió la conexión con el Kernel Scheduler. Terminando CPU.");
            break;
        }

        if (op != SCHED_DESPACHAR_PROCESO) {
            // Puede ser una interrupción que llegó mientras esperábamos proceso
            if (op == SCHED_INTERRUPCION_CPU) {
                uint32_t pid_ignorado;
                recv(fd_kernel_dispatch, &pid_ignorado, sizeof(uint32_t), MSG_WAITALL);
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

        // 3) Pedir el contexto de ejecución a Kernel Memory (CPU_OBTENER_CONTEXTO)
        t_contexto* contexto = malloc(sizeof(t_contexto));
        contexto->pid = (int)pid;
        contexto->tabla_segmentos = list_create(); // la tabla se llenará cuando KM la envíe

        enviar_operacion(fd_memoria, CPU_OBTENER_CONTEXTO);
        send(fd_memoria, &(contexto->pid), sizeof(int), 0);

        op_code resp_km = recibir_opcode_km();  // maneja NUEVO_MEMORY_STICK inline
        if (resp_km == MEM_RESPUESTA_CONTEXTO) {
            int size;
            void* buf = recibir_buffer(&size, fd_memoria);
            memcpy(&(contexto->registros), buf, sizeof(t_registros));
            free(buf);
            log_info(logger_cpu, "CPU %s: contexto del PID %d obtenido de Kernel Memory.", cpu_id, (int)pid);
        } else {
            log_error(logger_cpu, "CPU %s: error al obtener contexto del PID %d (resp KM: %d).",
                      cpu_id, (int)pid, resp_km);
            list_destroy(contexto->tabla_segmentos);
            free(contexto);
            continue;
        }

        // 4) Ejecutar el ciclo de instrucción hasta que el proceso se desaloje o termine
        ciclo_de_instruccion(contexto);

        // 5) Liberar recursos del contexto local
        list_destroy(contexto->tabla_segmentos);
        free(contexto);

        log_info(logger_cpu, "CPU %s: proceso PID %d finalizado o desalojado.", cpu_id, (int)pid);
    }

    return 0;
}