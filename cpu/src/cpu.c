#include "cpu.h"
#include "instrucciones.h"
#include "mmu.h"
#include <utils/utils.h>
#include <commons/string.h>


t_log* logger_cpu;
t_config* config_cpu;
char* cpu_id;
int fd_memoria;
int fd_kernel_dispatch;
int fd_kernel_interrupt;
t_list* lista_memory_sticks;
pthread_mutex_t mutex_memory_sticks;
bool interrupcion_pendiente = false;
pthread_mutex_t mutex_interrupcion = PTHREAD_MUTEX_INITIALIZER;


void inicializar_cpu(char* config_path, char* id) {
    cpu_id = strdup(id);
    config_cpu = config_create(config_path);

    // Logger con nivel configurable y nombre de archivo con identificador
    char* log_level_str = config_get_string_value(config_cpu, "LOG_LEVEL");
    char* log_filename = string_from_format("cpu_%s.log", id);
    logger_cpu = log_create(log_filename, cpu_id, true, log_level_from_string(log_level_str));
    free(log_filename);

    lista_memory_sticks = list_create();
    pthread_mutex_init(&mutex_memory_sticks, NULL);
}


void conectar_servidores() {
    //conexion a kernel memory
    char* ip_memoria = config_get_string_value(config_cpu, "IP_KERNEL_MEMORY");
    char* puerto_memoria = config_get_string_value(config_cpu, "PUERTO_KERNEL_MEMORY");
    fd_memoria = crear_conexion(ip_memoria, puerto_memoria);
    if (fd_memoria != -1) {
        // Handshake: le avisamos a KM que somos una CPU
        enviar_operacion(fd_memoria, HANDSHAKE_CPU);
        log_info(logger_cpu, "## Conectado a Kernel Memory");
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Memory");
    }

    //conexion a kernel scheduler (dispatch)
    char* ip_kernel = config_get_string_value(config_cpu, "IP_KERNEL_SCHEDULER");
    char* puerto_kernel = config_get_string_value(config_cpu, "PUERTO_KERNEL_SCHEDULER");
    fd_kernel_dispatch = crear_conexion(ip_kernel, puerto_kernel);

    if (fd_kernel_dispatch != -1) {
        // Handshake: enviamos HANDSHAKE_CPU, el scheduler responde HANDSHAKE_OK + ID asignado
        enviar_operacion(fd_kernel_dispatch, HANDSHAKE_CPU);
        t_op_code resp_hs;
        recv(fd_kernel_dispatch, &resp_hs, sizeof(t_op_code), MSG_WAITALL);   // HANDSHAKE_OK
        uint32_t id_asignado;
        recv(fd_kernel_dispatch, &id_asignado, sizeof(uint32_t), MSG_WAITALL); // ID asignado
        log_info(logger_cpu, "## Conectado a Kernel Scheduler (dispatch) - ID asignado: %d", id_asignado);
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Scheduler (dispatch)");
    }
    // TODO:
    // El Scheduler usa el MISMO socket (fd_kernel_dispatch) para enviar interrupciones.
    // Ver timerQuantum() en kernel_scheduler/src/main.c: usa socketCpu para enviar SCHED_INTERRUPCION_CPU.
    // El hilo de interrupciones escucha en ese mismo socket, pero eso genera concurrencia con el
    // ciclo principal. La solución es que el ciclo principal lea primero, y el hilo de interrupciones
    // NO se lanza por separado — las interrupciones se leen dentro del ciclo principal.
    fd_kernel_interrupt = fd_kernel_dispatch;
}


// recibir_opcode_km: lee el próximo t_op_code de Kernel Memory.
t_op_code recibir_opcode_km() {
    while (1) {
        t_op_code codigo;
        int n = recv(fd_memoria, &codigo, sizeof(t_op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "Se perdió la conexión con Kernel Memory");
            return (t_op_code)-1;
        }

        if (codigo == (t_op_code)NUEVO_MEMORY_STICK) {
            // Notificación de nuevo Memory Stick: conectar y volver a esperar
            char* ip = recibir_string(fd_memoria);
            char* puerto = recibir_string(fd_memoria);
            int fd_ms = crear_conexion(ip, puerto);

            if (fd_ms >= 0) {
                enviar_operacion(fd_ms, HANDSHAKE_CPU);
                log_info(logger_cpu, "## Conectado a Memory Stick en %s:%s", ip, puerto);

                int* fd_heap = malloc(sizeof(int));
                *fd_heap = fd_ms;

                pthread_mutex_lock(&mutex_memory_sticks);
                list_add(lista_memory_sticks, fd_heap);
                pthread_mutex_unlock(&mutex_memory_sticks);
            } else {
                log_error(logger_cpu, "No se pudo conectar al Memory Stick en %s:%s", ip, puerto);
            }
            free(ip);
            free(puerto);
            // No retorna: sigue el loop para leer el siguiente t_op_code
        } else {
            return codigo; // t_op_code que el llamador esperaba
        }
    }
}


// ------------------------------------------------------------------
// ----------------------| CICLO DE INSTRUCCIÓN |--------------------
// ------------------------------------------------------------------
// TODO: me gustaría que mejorar (o meter de manera mas eficiente) el destroy y free. Se repiten demasiado
void ciclo_de_instruccion(t_contexto* contexto) {
    bool proceso_activo = true;

    while (proceso_activo) {
        // 1) FETCH
        char* instruccion_raw = fetch(contexto);
        if (instruccion_raw == NULL || instruccion_raw[0] == '\0') {
            // Instrucción vacía = el archivo de instrucciones se acabó sin EXIT explícito
            log_error(logger_cpu, "PID: %d - No se pudo obtener instrucción (fin de archivo o error). Finalizando.",
                      contexto->pid);
            free(instruccion_raw);
            break;
        }

        // 2) PARSE
        char** partes = string_split(instruccion_raw, " ");
        t_instruccion_code codigo = string_to_enum(partes[0]);
        if (codigo == OP_ERROR) {
            log_error(logger_cpu, "PID: %d - Instrucción desconocida: %s. Finalizando.",
                      contexto->pid, partes[0]);
            string_array_destroy(partes);
            free(instruccion_raw);
            break;
        }

        // TODO: Log obligatorio del enunciado - Está bien usado el string_from_format?
        // "## PID: <PID> - Ejecutando: <INSTRUCCION> - <PARAMETROS>"
        char params[256] = "";
        for (int i = 1; partes[i] != NULL; i++) {
            if (i > 1) strcat(params, " ");
            string_from_format(params, partes[i]);
        }
        log_info(logger_cpu, "## PID: %d - Ejecutando: %s - %s",
                 contexto->pid, partes[0], params);

        // 3) EXECUTE
        bool modifico_pc = false;
        bool seg_fault = false;
        execute(codigo, partes, contexto, &modifico_pc, &seg_fault);

        if (seg_fault) { //valido q no sea segfault
            proceso_activo = false;
            string_array_destroy(partes);
            free(instruccion_raw);
            break;
        }

        // Incrementar PC (si no fue modificado por la instruccion)
        if (!modifico_pc) {
            contexto->registros.PC++;
        }

        // Si fue EXIT, el proceso terminó
        if (codigo == EXIT) {
            proceso_activo = false;
            string_array_destroy(partes);
            free(instruccion_raw);
            break;
        }

        // 4) CHECK INTERRUPT
        if (hay_interrupcion()) {
            log_info(logger_cpu, "## Interrupción recibida");
            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = false;
            pthread_mutex_unlock(&mutex_interrupcion);
            devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, NULL);
            proceso_activo = false;
        }

        // Limpieza de la iteración
        string_array_destroy(partes);
        free(instruccion_raw);
    }
}

// excecute 
void execute(t_instruccion_code codigo, char** partes, t_contexto* contexto,
                           bool* modifico_pc, bool* seg_fault) {
    *modifico_pc = false;
    *seg_fault   = false;

    switch (codigo) {
        // Instrucciones que resuelve la CPU sin acceso a memoria
        case NOOP: ejecutar_noop(contexto); break;
        case SET:  *modifico_pc = ejecutar_set(partes[1], partes[2], contexto); break;
        case SUM:  ejecutar_sum(partes[1], partes[2], contexto); break;
        case SUB:  ejecutar_sub(partes[1], partes[2], contexto); break;
        case JNZ:  *modifico_pc = ejecutar_jnz(partes[1], partes[2], contexto); break;

        // Instrucciones de memoria — pueden producir SEG_FAULT
        case MOV_IN:   *seg_fault = ejecutar_mov_in(partes[1], contexto);   break;
        case MOV_OUT:  *seg_fault = ejecutar_mov_out(partes[1], contexto);  break;
        case COPY_MEM: *seg_fault = ejecutar_copy_mem(partes[1], contexto); break;

        // Syscalls -> desalojan la CPU (el PC ya fue incrementado dentro de gestionar_syscalls)
        case MUTEX_CREATE_CPU:
        case MUTEX_LOCK_CPU:
        case MUTEX_UNLOCK_CPU:
        case MEM_ALLOC:
        case MEM_FREE:
        case SLEEP:
        case STDOUT:
        case STDIN:
        case INIT_PROC:
        case EXIT:
            gestionar_syscalls(contexto, CPU_PROCESO_DESALOJADO, partes);
            *modifico_pc = true;
            break;

        default:
            log_error(logger_cpu, "Instrucción desconocida: %s", partes[0]);
            break;
    }
}

// TODO: preguntar si el kernel recibe esto tal cual como lo paso acá (con las partes[i])
// Devuelve el proceso al Kernel en caso de desalojo/interrupcion.
void devolver_al_kernel(t_contexto* contexto, t_op_code motivo, char** partes) {
    // Guarda el contexto (registros) en Kernel Memory (CPU_GUARDAR_CONTEXTO)
    enviar_operacion(fd_memoria, CPU_GUARDAR_CONTEXTO);
    send(fd_memoria, &(contexto->pid), sizeof(int), 0);
    // KM espera: enviar_buffer → primero tamaño, luego los datos
    enviar_buffer(fd_memoria, &(contexto->registros), sizeof(t_registros));

    // Esperar confirmación de KM (RESP_OK)
    t_op_code respuesta_km = recibir_opcode_km();
    if (respuesta_km != RESP_OK) {
        log_error(logger_cpu, "PID: %d - Error al guardar contexto en KM (resp: %d)", contexto->pid, respuesta_km);
    }

    // Notifica al Kernel Scheduler el motivo del desalojo
    enviar_operacion(fd_kernel_dispatch, motivo);
    send(fd_kernel_dispatch, &(contexto->pid), sizeof(int), 0);

    // Si hay parámetros de syscall, enviarlos (e.g. nombre del mutex, tiempo de sleep, etc.)
    // partes[0] es el nombre de la instrucción, partes[1..n] son los argumentos
    if (partes != NULL) {
        int i = 0;
        while (partes[i] != NULL) {
            enviar_string(fd_kernel_dispatch, partes[i]);
            i++;
        }
        // Centinela vacío para que el scheduler sepa que terminaron los params
        enviar_string(fd_kernel_dispatch, "");
    }

    log_info(logger_cpu, "PID: %d - Contexto devuelto al kernel - Motivo: %d", contexto->pid, motivo);
}

char* fetch(t_contexto* contexto) {
    // Log obligatorio del enunciado: "## PID: <PID> - FETCH - Program Counter: <PC>"
    log_info(logger_cpu, "## PID: %d - FETCH - Program Counter: %d",
             contexto->pid, contexto->registros.PC);

    // Enviar pedido a Kernel Memory usando el t_op_code correcto del protocolo
    enviar_operacion(fd_memoria, CPU_FETCH_INSTRUCCION);
    send(fd_memoria, &(contexto->pid), sizeof(int), 0);
    send(fd_memoria, &(contexto->registros.PC), sizeof(uint32_t), 0);

    // KM responde: MEM_RESPUESTA_INSTRUCCION + string con la instrucción
    // Usamos recibir_opcode_km() para manejar inline NUEVO_MEMORY_STICK
    t_op_code resp = recibir_opcode_km();
    if (resp == (t_op_code)-1) {
        log_error(logger_cpu, "PID: %d - Se perdió la conexión con Kernel Memory en FETCH", contexto->pid);
        return NULL;
    }
    if (resp != MEM_RESPUESTA_INSTRUCCION) {
        log_error(logger_cpu, "PID: %d - Respuesta inesperada de KM en FETCH: %d", contexto->pid, resp);
        return NULL;
    }

    char* instruccion = recibir_string(fd_memoria);
    if (instruccion == NULL) {
        log_error(logger_cpu, "PID: %d - Error al recibir instrucción del Kernel Memory", contexto->pid);
    }
    return instruccion;
}


// TODO: Está desactivado, Si el kernel usa sockets separados, nos sirve. Si no, no
// Hilo que escucha el socket de dispatch para recibir interrupciones del Scheduler.
// El Scheduler envía: SCHED_INTERRUPCION_CPU (t_op_code) + PID (uint32_t) al expirar el quantum.
// NOTA: Como el Scheduler usa el mismo socket para dispatch e interrupciones, este hilo
// y el ciclo principal compiten por ese socket. Para CK2 esta función existe pero NO se
// lanza como hilo separado — las interrupciones se detectan vía hay_interrupcion() que
// es chequeada al final de cada ciclo. Si el grupo define un socket separado para
// interrupciones, este hilo sí se puede activar (descomentar en main.c).
void* hilo_escucha_interrupciones(void* arg) {
    int socket_interrupt = *(int*)arg;

    while (1) {
        t_op_code cod_op;
        int n = recv(socket_interrupt, &cod_op, sizeof(t_op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "Se perdió la conexión de interrupciones con el Kernel Scheduler.");
            break;
        }

        if (cod_op == SCHED_INTERRUPCION_CPU) {
            // El scheduler también envía el PID al que va dirigida la interrupción
            uint32_t pid_interrumpido;
            recv(socket_interrupt, &pid_interrumpido, sizeof(uint32_t), MSG_WAITALL);

            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = true;
            pthread_mutex_unlock(&mutex_interrupcion);

            log_info(logger_cpu, "## Interrupción recibida para PID: %d", pid_interrumpido);
        } else {
            log_warning(logger_cpu, "## Mensaje inesperado en socket de interrupciones: op=%d", cod_op);
        }
    }
    return NULL;
}


// ------------------- AUX --------------------
bool hay_interrupcion() {
    bool resultado;
    pthread_mutex_lock(&mutex_interrupcion);
    resultado = interrupcion_pendiente;
    pthread_mutex_unlock(&mutex_interrupcion);
    return resultado;
}