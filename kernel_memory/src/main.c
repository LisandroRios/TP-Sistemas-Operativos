#include <utils/utils.h>
#include "kernel_memory.h"

// Variables globales definidas acá (el .h las declara como extern)
t_list*         tabla_procesos;
pthread_mutex_t mutex_tabla_procesos;
char*           scripts_basepath;
int             instruction_delay_ms;

// ── buscar_proceso ────────────────────────────────────────────────────────────
// Recorre la lista buscando el proceso con ese PID.
// Devuelve el puntero al contexto, o NULL si no existe.
t_contexto_proceso* buscar_proceso(int pid) {
    // list_find recibe la lista y un predicado (función que devuelve bool).
    // Le pasamos una lambda que compara el pid del elemento con el buscado.
    bool _mismo_pid(void* elemento) {
        return ((t_contexto_proceso*)elemento)->pid == pid;
    }
    return list_find(tabla_procesos, _mismo_pid);
}

// ── crear_proceso ─────────────────────────────────────────────────────────────
// Crea el contexto para un PID nuevo, con todos los registros en 0
// (así lo pide el enunciado: "inicializando todos los registros con valor 0").
void crear_proceso(int pid, char* path_relativo) {
    t_contexto_proceso* ctx = malloc(sizeof(t_contexto_proceso));

    ctx->pid = pid;

    // Poner todos los registros en 0 de una sola vez con memset
    memset(&ctx->registros, 0, sizeof(t_registros_cpu));

    // Armar el path completo: basepath + "/" + path_relativo
    // Ejemplo: "/home/utnso/scripts" + "/" + "proceso1.txt"
    ctx->path_instrucciones = malloc(
        strlen(scripts_basepath) + strlen(path_relativo) + 2
    );
    sprintf(ctx->path_instrucciones, "%s/%s", scripts_basepath, path_relativo);

    // Tabla de segmentos vacía por ahora (CK3)
    ctx->tabla_segmentos = list_create();

    pthread_mutex_lock(&mutex_tabla_procesos);
    list_add(tabla_procesos, ctx);
    pthread_mutex_unlock(&mutex_tabla_procesos);

    // Log obligatorio del enunciado
    log_info(logger, "## PID: %d - Proceso Creado", pid);
}

// ── finalizar_proceso ─────────────────────────────────────────────────────────
// Libera toda la memoria del contexto y lo saca de la lista.
void finalizar_proceso(int pid) {
    pthread_mutex_lock(&mutex_tabla_procesos);

    bool _mismo_pid(void* e) {
        return ((t_contexto_proceso*)e)->pid == pid;
    }

    // list_remove_by_condition saca el elemento y devuelve el puntero
    t_contexto_proceso* ctx = list_remove_by_condition(tabla_procesos, _mismo_pid);

    pthread_mutex_unlock(&mutex_tabla_procesos);

    if (ctx == NULL) {
        log_error(logger, "finalizar_proceso: PID %d no encontrado", pid);
        return;
    }

    free(ctx->path_instrucciones);
    list_destroy(ctx->tabla_segmentos); // en CK2 está vacía, igual la limpiamos
    free(ctx);
}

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

void* handler_cliente(void* arg) {
    int socket = *(int*)arg; //casteamos a puntero a int y desreferenciamos para obtener valor del socket
    free(arg); //ya con el valor liberamos el malloc del main

    // leer el handshake inicial
    t_op_code codigo;
    recv(socket, &codigo, sizeof(t_op_code), 0);

    switch(codigo) {
        case HANDSHAKE_CPU: {
            log_info(logger, "## CPU Conectada");
            int* fd_cpu = malloc(sizeof(int));
            *fd_cpu = socket;

            pthread_mutex_lock(&mutex_cpus);
            list_add(lista_cpus, fd_cpu);
            // notificarle los memory sticks que ya existen
            for (int i = 0; i < list_size(lista_memory_sticks); i++) {
                t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
                enviar_operacion(socket, NUEVO_MEMORY_STICK);
                enviar_string(socket, ms->ip);
                enviar_string(socket, ms->puerto);
            }
            pthread_mutex_unlock(&mutex_cpus);

            atender_cpu(socket);  // ← acá el hilo se queda atendiendo
            // cuando atender_cpu retorna, la CPU se desconectó
            // sacar el fd de la lista
            pthread_mutex_lock(&mutex_cpus);
            list_remove_element(lista_cpus, fd_cpu);
            pthread_mutex_unlock(&mutex_cpus);
            free(fd_cpu);
            return NULL;
        };
            
        case HANDSHAKE_IO:
            log_error(logger, "## IO Conectada a memory");
            break;
        case HANDSHAKE_MEMORY_STICK: {
            char* ip = recibir_string(socket);
            char* puerto = recibir_string(socket);
            log_info(logger, "## Memory Stick Conectado");
                // guardar info
            t_info_memory_stick* memoryStick  = malloc(sizeof(t_info_memory_stick));
            memoryStick ->ip = strdup(ip);
            memoryStick ->puerto = strdup(puerto);
            list_add(lista_memory_sticks, memoryStick );
            notificar_nuevo_memory_stick(ip, puerto);
            free(ip);
            free(puerto);
            close(socket);
            return NULL;
        }
        case HANDSHAKE_SWAP:
            log_info(logger, "## SWAP Conectado");
            // atender_swap(socket);
            break;
        case HANDSHAKE_KERNEL_SCHEDULER:
            log_info(logger, "## SCHEDULER Conectado");
            atender_scheduler(socket);
            return NULL;     
        default:
            log_error(logger, "Handshake desconocido: %d", codigo);
            close(socket);
            return NULL;
    }

    t_op_code respuestaExitosa = HANDSHAKE_OK;
    send(socket, &respuestaExitosa, sizeof(t_op_code), 0);

    close(socket);
    return NULL;
}

int main(int argc, char* argv[]) {
    
    lista_cpus = list_create();
    lista_memory_sticks = list_create();
    tabla_procesos = list_create();                   // ← NUEVO: inicializar tabla de procesos
    
    pthread_mutex_init(&mutex_cpus, NULL);
    pthread_mutex_init(&mutex_tabla_procesos, NULL);  // ← NUEVO: inicializar su mutex

    logger = log_create("log.log", "Memory", 1, LOG_LEVEL_DEBUG);
    
    t_config* config = config_create(argv[1]);

    char* puertoEscucha = config_get_string_value(config, "PUERTO_ESCUCHA");
    scripts_basepath = "/home/utnso/scripts";         // ← NUEVO: hardcodeado por ahora
                                                      // porque no está en el .config todavía

    int socketMemory = iniciar_servidor(puertoEscucha);
    if (socketMemory < 0) {
        log_error(logger, "No se pudo iniciar el servidor");
        return -1;
    }
    log_info(logger, "Servidor listo para recibir conexiones");


    while (1) {

        int socketCliente = esperar_cliente(socketMemory); //esperamos cliente
        if (socketCliente < 0) continue;

        int* fd = malloc(sizeof(int));
        *fd = socketCliente;

        pthread_t hilo;
        pthread_create(&hilo, NULL, handler_cliente , fd);
        pthread_detach(hilo);

    }

    return 0;
}