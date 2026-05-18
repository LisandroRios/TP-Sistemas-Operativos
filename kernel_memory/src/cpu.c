#include <utils/utils.h>
#include <kernel_memory.h>
#include <stdio.h>


// ── atender_cpu ───────────────────────────────────────────────────────────────
// Se llama desde handler_cliente cuando el handshake es HANDSHAKE_CPU.
// Queda en un loop infinito atendiendo pedidos hasta que la CPU se desconecte.
void atender_cpu(int socket) {
    op_code operacion;

    while (1) {
        // Recibir el código de operación que manda la CPU
        int bytes = recv(socket, &operacion, sizeof(op_code), 0);

        // Si recv devuelve 0 o negativo, la CPU se desconectó
        if (bytes <= 0) {
            log_info(logger, "## CPU desconectada");
            break;
        }

        switch (operacion) {

        case CPU_FETCH_INSTRUCCION: {
            // La CPU manda: PID (int) + PC (uint32_t)
            // Nosotros devolvemos: la línea de instrucción como string
            int pid;
            uint32_t pc;
            recv(socket, &pid, sizeof(int), 0);
            recv(socket, &pc, sizeof(uint32_t), 0);

            pthread_mutex_lock(&mutex_tabla_procesos);
            t_contexto_proceso* ctx = buscar_proceso(pid);
            pthread_mutex_unlock(&mutex_tabla_procesos);

            if (ctx == NULL) {
                log_error(logger, "## Fetch: PID %d no encontrado", pid);
                enviar_operacion(socket, RESP_ERROR);
                break;
            }

            // Abrir el archivo de instrucciones y leer la línea número PC
            FILE* archivo = fopen(ctx->path_instrucciones, "r");
            if (archivo == NULL) {
                log_error(logger, "## No se pudo abrir %s", ctx->path_instrucciones);
                enviar_operacion(socket, RESP_ERROR);
                break;
            }

            char linea[256];
            uint32_t linea_actual = 0;
            char* instruccion = NULL;

            // Recorrer línea por línea hasta llegar a la número PC
            while (fgets(linea, sizeof(linea), archivo)) {
                if (linea_actual == pc) {
                    // Sacar el '\n' del final si existe
                    linea[strcspn(linea, "\n")] = '\0';
                    instruccion = strdup(linea);
                    break;
                }
                linea_actual++;
            }
            fclose(archivo);

            // Log obligatorio del enunciado
            log_info(logger, "## PID: %d - Solicitud de Instrucción - Program Counter: %d",
                     pid, pc);

            // Enviar respuesta
            enviar_operacion(socket, MEM_RESPUESTA_INSTRUCCION);
            if (instruccion != NULL) {
                enviar_string(socket, instruccion);
                free(instruccion);
            } else {
                // PC fuera del archivo = proceso terminó sus instrucciones
                enviar_string(socket, "");
            }
            break;
        }

        case CPU_OBTENER_CONTEXTO: {
            // La CPU manda: PID (int)
            // Nosotros devolvemos: struct t_registros_cpu completo
            int pid;
            recv(socket, &pid, sizeof(int), 0);

            pthread_mutex_lock(&mutex_tabla_procesos);
            t_contexto_proceso* ctx = buscar_proceso(pid);
            pthread_mutex_unlock(&mutex_tabla_procesos);

            if (ctx == NULL) {
                log_error(logger, "## Contexto: PID %d no encontrado", pid);
                enviar_operacion(socket, RESP_ERROR);
                break;
            }

            log_info(logger, "## PID: %d - Obtener Contexto", pid);

            enviar_operacion(socket, MEM_RESPUESTA_CONTEXTO);
            // Enviamos el struct de registros de una sola vez como bloque de bytes
            enviar_buffer(socket, &ctx->registros, sizeof(t_registros_cpu));
            break;
        }

        case CPU_GUARDAR_CONTEXTO: {
            // La CPU manda: PID (int) + struct t_registros_cpu completo
            // Nosotros guardamos los registros y respondemos OK
            int pid;
            recv(socket, &pid, sizeof(int), 0);

            int size;
            // recibir_buffer nos da el bloque de bytes y su tamaño
            void* datos = recibir_buffer(&size, socket);

            pthread_mutex_lock(&mutex_tabla_procesos);
            t_contexto_proceso* ctx = buscar_proceso(pid);

            if (ctx != NULL) {
                // Copiamos los registros recibidos al contexto guardado
                memcpy(&ctx->registros, datos, sizeof(t_registros_cpu));
            }
            pthread_mutex_unlock(&mutex_tabla_procesos);

            free(datos);

            log_info(logger, "## PID: %d - Guardar Contexto", pid);

            enviar_operacion(socket, RESP_OK);
            break;
        }

        case CPU_MEM_LEER:
        case CPU_MEM_ESCRIBIR:
        case CPU_MEM_ALLOC:
        case CPU_MEM_FREE: {
            // CK2: no implementamos memoria real todavía.
            // Leemos lo que manda la CPU para no dejar el socket sucio,
            // y respondemos OK.
            int pid;
            recv(socket, &pid, sizeof(int), 0);

            // Leer y descartar el resto del payload
            int size;
            void* payload = recibir_buffer(&size, socket);
            free(payload);

            log_info(logger, "## PID: %d - Operacion de memoria (mock OK)", pid);

            enviar_operacion(socket, RESP_OK);
            break;
        }

        default:
            log_error(logger, "## CPU: operacion desconocida %d", operacion);
            break;
        }
    }

    close(socket);
}

