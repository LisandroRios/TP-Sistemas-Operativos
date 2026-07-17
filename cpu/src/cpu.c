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
uint32_t motivo_interrupcion_pendiente = 0;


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
        // Handshake: el scheduler usa recibirHandshake() que manda HANDSHAKE_OK automático,
        // y luego manda el ID asignado por separado.
        enviar_operacion(fd_kernel_dispatch, HANDSHAKE_CPU);
        // 1) Leer y descartar el HANDSHAKE_OK que manda recibirHandshake()
        uint32_t handshake_ok;
        recv(fd_kernel_dispatch, &handshake_ok, sizeof(uint32_t), MSG_WAITALL);
        // 2) Ahora sí leer el ID asignado
        uint32_t id_asignado;
        recv(fd_kernel_dispatch, &id_asignado, sizeof(uint32_t), MSG_WAITALL);
        log_info(logger_cpu, "## Conectado a Kernel Scheduler (dispatch) - ID asignado: %d", id_asignado);
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Scheduler (dispatch)");
    }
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
            uint32_t base_fisica, tamanio;
            recv(fd_memoria, &base_fisica, sizeof(uint32_t), MSG_WAITALL);
            recv(fd_memoria, &tamanio,     sizeof(uint32_t), MSG_WAITALL);
            int fd_ms = crear_conexion(ip, puerto);

            t_ms_conectado* ms = malloc(sizeof(t_ms_conectado));
            ms->base = base_fisica;
            ms->tamaño = tamanio;

            if (fd_ms >= 0) {
                enviar_operacion(fd_ms, HANDSHAKE_CPU);
                log_info(logger_cpu, "## Conectado a Memory Stick en %s:%s", ip, puerto);
                ms->fd = fd_ms;
            } else {
                log_error(logger_cpu, "No se pudo conectar al Memory Stick en %s:%s - direcciones [%u,%u) quedan marcadas como memoria corrupta", ip, puerto, base_fisica, base_fisica + tamanio);
                // Se registra igual (con un fd invalido y unico) para que un acceso a este
                // rango lo detecte como memoria corrupta en vez de ignorarlo silenciosamente.
                static int siguienteFdMuerto = -2;
                ms->fd = siguienteFdMuerto--;
            }

            pthread_mutex_lock(&mutex_memory_sticks);
            list_add(lista_memory_sticks, ms);
            pthread_mutex_unlock(&mutex_memory_sticks);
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
void ciclo_de_instruccion(t_contexto* contexto) {
    bool proceso_activo = true;

    while (proceso_activo) {
        char* instruccion_raw = NULL;
        char** partes = NULL;

        // 1) FETCH
        instruccion_raw = fetch(contexto);
        if (instruccion_raw == NULL || instruccion_raw[0] == '\0') {
            log_error(logger_cpu, "PID: %d - No se pudo obtener instrucción (fin de archivo o error). Finalizando.",
                      contexto->pid);
            proceso_activo = false;
            goto cleanup; 
        }

        // 2) PARSE
        partes = string_split(instruccion_raw, " ");
        t_instruccion_code codigo = string_to_enum(partes[0]);
        if (codigo == OP_ERROR) {
            log_error(logger_cpu, "PID: %d - Instrucción desconocida: %s. Finalizando.",
                      contexto->pid, partes[0]);
            devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, MOTIVO_INSTRUCCION_INVALIDA, NULL);
            proceso_activo = false;
            goto cleanup;
        }

        // Log obligatorio del enunciado: "## PID: <PID> - Ejecutando: <INSTRUCCION> - <PARAMETROS>"
        char params[256] = "";
        for (int i = 1; partes[i] != NULL; i++) {
            if (i > 1) strcat(params, " ");
            strcat(params, partes[i]); // si da problemas, volvemos al string_from_format
        }
        log_info(logger_cpu, "## PID: %d - Ejecutando: %s - %s",
                 contexto->pid, partes[0], params);

        // 3) EXECUTE
        bool modifico_pc = false;
        bool seg_fault = false;
        bool debe_ceder_cpu = false;
        execute(codigo, partes, contexto, &modifico_pc, &seg_fault, &debe_ceder_cpu);

        if (seg_fault) { //valido q no sea segfault
            proceso_activo = false;
            goto cleanup;
        }

        // Incrementar PC (si no fue modificado por la instruccion)
        if (!modifico_pc) {
            contexto->registros.PC++;
        }

        // Si fue EXIT, el proceso terminó
        if (codigo == EXIT) {
            proceso_activo = false;
            goto cleanup;
        }

        // La syscall recien ejecutada bloqueo al proceso (IO) o lo desalojo (MUTEX_LOCK
        // que encontro el mutex ocupado): hay que devolver el control al Kernel Scheduler
        // y dejar de fetchear instrucciones de esta PID.
        if (debe_ceder_cpu) {
            proceso_activo = false;
            goto cleanup;
        }

        // 4) CHECK INTERRUPT (solo tiene sentido si el proceso sigue activo en esta CPU)
        chequear_interrupcion_no_bloqueante();
        if (hay_interrupcion()) {
            log_info(logger_cpu, "## Interrupción recibida");
            pthread_mutex_lock(&mutex_interrupcion);
            uint32_t motivo = motivo_interrupcion_pendiente;
            interrupcion_pendiente = false;
            pthread_mutex_unlock(&mutex_interrupcion);
            devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, motivo, NULL);
            proceso_activo = false;
        }
    cleanup:
        if (partes != NULL) {
            string_array_destroy(partes);
        }
        free(instruccion_raw);
    }
}

// forward declaration: definida mas abajo, junto a solicitar_mem_alloc
static void notificar_mem_alloc_pendiente(t_contexto* contexto, int id_segmento, uint32_t tamanio);

// excecute
void execute(t_instruccion_code codigo, char** partes, t_contexto* contexto,
                           bool* modifico_pc, bool* seg_fault, bool* debe_ceder_cpu) {
    *modifico_pc = false;
    *seg_fault   = false;
    *debe_ceder_cpu = false;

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

        // MUTEX_CREATE/MUTEX_UNLOCK nunca bloquean al proceso: sigue en la misma CPU.
        case MUTEX_CREATE_INS:
        case MUTEX_UNLOCK_INS:
            gestionar_syscalls(contexto, CPU_SYSCALL_MUTEX, partes);
            *modifico_pc = true;
            *debe_ceder_cpu = false;
            break;

        // MUTEX_LOCK puede o no bloquear: solo el Scheduler lo sabe (depende de si el
        // mutex estaba libre u ocupado), asi que esperamos su confirmacion explicita.
        case MUTEX_LOCK_INS:
            gestionar_syscalls(contexto, CPU_SYSCALL_MUTEX, partes);
            *modifico_pc = true;
            *debe_ceder_cpu = esperar_confirmacion_mutex_lock(contexto);
            break;

        // SLEEP/STDIN/STDOUT siempre bloquean al proceso: la CPU cede el control.
        case SLEEP:
        case STDOUT:
        case STDIN:
            gestionar_syscalls(contexto, CPU_SYSCALL_IO, partes);
            *modifico_pc = true;
            *debe_ceder_cpu = true;
            break;

        // INIT_PROC no bloquea al proceso padre: sigue ejecutando en la misma CPU.
        case INIT_PROC:
            gestionar_syscalls(contexto, CPU_SYSCALL_INIT_PROC, partes);
            *modifico_pc = true;
            *debe_ceder_cpu = false;
            break;

        case EXIT:
            gestionar_syscalls(contexto, CPU_PROCESO_DESALOJADO, partes); // con motivo EXIT
            *modifico_pc = true;
            break;

        // MEM_ALLOC: el Scheduler reenvia el pedido a Kernel Memory. Si entra de una,
        // no cede la CPU (caso comun). Si hace falta compactar, el proceso se bloquea
        // hasta que el Scheduler consiga crear el segmento pendiente.
        // MEM_FREE: el Scheduler reenvia el pedido; nunca cede la CPU, no hay caso pendiente.
        case MEM_ALLOC: {
            int id_segmento = atoi(partes[1]);
            uint32_t tamanio = (uint32_t)atoi(partes[2]);
            t_resultado_mem_alloc resultado = solicitar_mem_alloc(contexto, id_segmento, tamanio);
            contexto->registros.PC++;
            *modifico_pc = true;

            if (resultado == MEM_ALLOC_PENDIENTE) {
                notificar_mem_alloc_pendiente(contexto, id_segmento, tamanio);
                *debe_ceder_cpu = true;
            } else {
                if (resultado == MEM_ALLOC_ERROR) {
                    log_error(logger_cpu, "PID: %d - Kernel Memory rechazo MEM_ALLOC segmento %d", contexto->pid, id_segmento);
                }
                *debe_ceder_cpu = false;
            }
            break;
        }
        case MEM_FREE: {
            int id_segmento = atoi(partes[1]);
            if (!solicitar_mem_free(contexto, id_segmento)) {
                log_error(logger_cpu, "PID: %d - Kernel Memory rechazo MEM_FREE segmento %d", contexto->pid, id_segmento);
            }
            contexto->registros.PC++;
            *modifico_pc = true;
            *debe_ceder_cpu = false;
            break;
        }

        default:
            log_error(logger_cpu, "Instrucción desconocida: %s", partes[0]);
            break;
    }
}

// Auxiliar: resuelve un nombre de registro a su valor numérico (1 o 4 bytes según corresponda).
static uint32_t leer_valor_registro(t_contexto* contexto, char* nombre_registro) {
    void* ptr = obtener_puntero_a_registro(contexto, nombre_registro);
    return es_registro_8bit(nombre_registro) ? (uint32_t)(*(uint8_t*)ptr) : (*(uint32_t*)ptr);
}

// Devuelve el proceso al Kernel en caso de desalojo/interrupcion/syscall.
// Cada op_code tiene su propio formato binario, acorde al protocolo definido con el Scheduler
// (nunca incluye registros/contexto: eso queda exclusivamente entre CPU y Kernel Memory).

void devolver_al_kernel(t_contexto* contexto, t_op_code op ,uint32_t motivo, char** partes) {
    // Guarda el contexto (registros) en Kernel Memory (CPU_GUARDAR_CONTEXTO)
    enviar_operacion(fd_memoria, CPU_GUARDAR_CONTEXTO);
    send(fd_memoria, &(contexto->pid), sizeof(uint32_t), 0);
    // KM espera: enviar_buffer -> primero tamaño, luego los datos
    enviar_buffer(fd_memoria, &(contexto->registros), sizeof(t_registros));

    // Esperar confirmación de KM (RESP_OK)
    t_op_code respuesta_km = recibir_opcode_km();
    if (respuesta_km != RESP_OK) {
        log_error(logger_cpu, "PID: %d - Error al guardar contexto en KM (resp: %d)", contexto->pid, respuesta_km);
    }

    // Notifica al Kernel Scheduler el motivo del desalojo/syscall
    enviar_operacion(fd_kernel_dispatch, op);
    send(fd_kernel_dispatch, &(contexto->pid), sizeof(uint32_t), 0);

    switch (op) {
        case CPU_PROCESO_DESALOJADO:
            send(fd_kernel_dispatch, &motivo, sizeof(uint32_t), 0);
            break;

        case CPU_SYSCALL_MUTEX: {
            uint8_t tipo;
            if (strcmp(partes[0], "MUTEX_CREATE") == 0) tipo = MUTEX_CREATE;
            else if (strcmp(partes[0], "MUTEX_LOCK") == 0) tipo = MUTEX_LOCK;
            else tipo = MUTEX_UNLOCK;

            send(fd_kernel_dispatch, &tipo, sizeof(uint8_t), 0);
            enviar_string(fd_kernel_dispatch, partes[1]); // nombre del mutex
            break;
        }

        case CPU_SYSCALL_IO: {
            uint8_t tipoIO = (strcmp(partes[0], "SLEEP") == 0)  ? CPU_SCHED_SLEEP  :
                              (strcmp(partes[0], "STDIN") == 0) ? CPU_SCHED_STDIN  :
                                                                   CPU_SCHED_STDOUT;
            send(fd_kernel_dispatch, &tipoIO, sizeof(uint8_t), 0);

            if (tipoIO == CPU_SCHED_SLEEP) {
                uint32_t tiempo = (uint32_t)atoi(partes[1]);
                send(fd_kernel_dispatch, &tiempo, sizeof(uint32_t), 0);
            } else {
                // STDIN/STDOUT: partes[1]/partes[2] son registros con la dir. lógica y el tamaño
                uint32_t dirLogica = leer_valor_registro(contexto, partes[1]);
                uint32_t tamanio   = leer_valor_registro(contexto, partes[2]);
                send(fd_kernel_dispatch, &dirLogica, sizeof(uint32_t), 0);
                send(fd_kernel_dispatch, &tamanio,   sizeof(uint32_t), 0);
            }
            break;
        }

        case CPU_SYSCALL_INIT_PROC: {
            enviar_string(fd_kernel_dispatch, partes[1]); // path del pseudocódigo
            uint32_t prioridad = (uint32_t)atoi(partes[2]);
            send(fd_kernel_dispatch, &prioridad, sizeof(uint32_t), 0);
            break;
        }

        default:
            break;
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
            uint32_t motivo;
            recv(socket_interrupt, &pid_interrumpido, sizeof(uint32_t), MSG_WAITALL);
            recv(socket_interrupt, &motivo, sizeof(uint32_t), MSG_WAITALL);

            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = true;
            motivo_interrupcion_pendiente = motivo;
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

// Chequeo NO bloqueante de fd_kernel_dispatch: si el Kernel Scheduler mando una
// SCHED_INTERRUPCION_CPU, la levantamos y la guardamos para que el Check Interrupt
// la vea. Si no hay nada esperando, recv con MSG_DONTWAIT vuelve al instante sin bloquear
// (mismo fd que usa el loop principal de main() para esperar SCHED_DESPACHAR_PROCESO,
// pero nunca hay dos hilos leyendolo a la vez: todo pasa en el hilo de ciclo_de_instruccion).
void chequear_interrupcion_no_bloqueante() {
    t_op_code cod_op;
    int n = recv(fd_kernel_dispatch, &cod_op, sizeof(t_op_code), MSG_DONTWAIT);
    if (n <= 0) {
        return; // nada pendiente (EAGAIN/EWOULDBLOCK) o conexion caida; no hacemos nada aca
    }

    if (cod_op == SCHED_INTERRUPCION_CPU) {
        uint32_t pid_interrumpido;
        uint32_t motivo;
        recv(fd_kernel_dispatch, &pid_interrumpido, sizeof(uint32_t), MSG_WAITALL);
        recv(fd_kernel_dispatch, &motivo, sizeof(uint32_t), MSG_WAITALL);

        pthread_mutex_lock(&mutex_interrupcion);
        interrupcion_pendiente = true;
        motivo_interrupcion_pendiente = motivo;
        pthread_mutex_unlock(&mutex_interrupcion);
    } else {
        log_warning(logger_cpu, "## Mensaje inesperado chequeando interrupciones: op=%d", cod_op);
    }
}

// Espera bloqueante la confirmacion del Kernel Scheduler tras un MUTEX_LOCK: devuelve
// true si el proceso quedo bloqueado (hay que ceder la CPU) o false si tomo el mutex
// libremente (sigue ejecutando). Si en el medio llega una interrupcion entrelazada
// (fin de quantum, desalojo por prioridad/compactacion mandado por otro hilo del
// Scheduler), la drenamos y la dejamos pendiente para el proximo Check Interrupt.
bool esperar_confirmacion_mutex_lock(t_contexto* contexto) {
    while (1) {
        t_op_code cod_op;
        int n = recv(fd_kernel_dispatch, &cod_op, sizeof(t_op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "PID: %d - Se perdio la conexion con el Kernel Scheduler esperando confirmacion de MUTEX_LOCK", contexto->pid);
            return false;
        }

        if (cod_op == SCHED_INTERRUPCION_CPU) {
            uint32_t pid_interrumpido;
            uint32_t motivo;
            recv(fd_kernel_dispatch, &pid_interrumpido, sizeof(uint32_t), MSG_WAITALL);
            recv(fd_kernel_dispatch, &motivo, sizeof(uint32_t), MSG_WAITALL);

            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = true;
            motivo_interrupcion_pendiente = motivo;
            pthread_mutex_unlock(&mutex_interrupcion);
            continue; // seguimos esperando la confirmacion real del mutex
        }

        if (cod_op == SCHED_RESP_MUTEX_LOCK) {
            uint8_t bloqueo = 0;
            recv(fd_kernel_dispatch, &bloqueo, sizeof(uint8_t), MSG_WAITALL);
            return bloqueo != 0;
        }

        log_warning(logger_cpu, "PID: %d - Mensaje inesperado esperando confirmacion de MUTEX_LOCK: op=%d", contexto->pid, cod_op);
        return false;
    }
}

// Espera bloqueante la respuesta (RESP_OK/RESP_ERROR/RESP_PENDIENTE) del
// Scheduler a un pedido CPU_MEM_ALLOC/CPU_MEM_FREE. Mismo patron que
// esperar_confirmacion_mutex_lock: si llega una interrupcion entrelazada,
// la drena y la deja pendiente.
static t_resultado_mem_alloc esperar_respuesta_mem(t_contexto* contexto) {
    while (1) {
        t_op_code cod_op;
        int n = recv(fd_kernel_dispatch, &cod_op, sizeof(t_op_code), MSG_WAITALL);
        if (n <= 0) {
            log_error(logger_cpu, "PID: %d - Se perdio la conexion con el Kernel Scheduler esperando respuesta de MEM_ALLOC/MEM_FREE", contexto->pid);
            return MEM_ALLOC_ERROR;
        }

        if (cod_op == SCHED_INTERRUPCION_CPU) {
            uint32_t pid_interrumpido;
            uint32_t motivo;
            recv(fd_kernel_dispatch, &pid_interrumpido, sizeof(uint32_t), MSG_WAITALL);
            recv(fd_kernel_dispatch, &motivo, sizeof(uint32_t), MSG_WAITALL);

            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = true;
            motivo_interrupcion_pendiente = motivo;
            pthread_mutex_unlock(&mutex_interrupcion);
            continue;
        }

        if (cod_op == RESP_OK) return MEM_ALLOC_OK;
        if (cod_op == RESP_PENDIENTE) return MEM_ALLOC_PENDIENTE;
        return MEM_ALLOC_ERROR;
    }
}

// Refresca la tabla de segmentos local del contexto pidiendole el contexto de
// nuevo a Kernel Memory. La CPU solo llena contexto->tabla_segmentos una vez,
// al recibir el proceso del Scheduler; un MEM_ALLOC/MEM_FREE posterior crea o
// elimina el segmento en Kernel Memory pero nunca actualizaba esta copia local,
// asi que la MMU (traducir_direccion/buscar_segmento) seguia viendo la tabla
// vieja hasta el proximo despacho -> SEG_FAULT falso sobre un segmento que
// en realidad existe. Los registros que devuelve KM se descartan: la copia
// local es la vigente, ya que el proceso sigue ejecutando en esta misma CPU.
static void refrescar_tabla_segmentos(t_contexto* contexto) {
    enviar_operacion(fd_memoria, CPU_OBTENER_CONTEXTO);
    send(fd_memoria, &(contexto->pid), sizeof(int), 0);

    t_op_code respuesta_km = recibir_opcode_km();
    if (respuesta_km != MEM_RESPUESTA_CONTEXTO) {
        log_error(logger_cpu, "PID: %d - Error al refrescar tabla de segmentos (resp KM: %d)",
                  contexto->pid, respuesta_km);
        return;
    }

    int size;
    void* buffer = recibir_buffer(&size, fd_memoria);
    free(buffer);

    list_destroy_and_destroy_elements(contexto->tabla_segmentos, free);
    contexto->tabla_segmentos = list_create();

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
}

// El proceso queda bloqueado esperando que Kernel Memory pueda crear el
// segmento pendiente tras una compactación. Guarda el contexto (igual que
// cualquier otro bloqueo/desalojo, vía CPU_GUARDAR_CONTEXTO) y le avisa al
// Scheduler con el id de segmento y tamaño pendientes, para que reintente
// cuando le llegue el aviso de memoria nueva (MEM_NUEVA_MEMORIA). No se llama
// a devolver_al_kernel porque ese helper está pensado para las syscalls que
// se parsean desde `partes`, y acá los valores ya vienen como int/uint32_t.
static void notificar_mem_alloc_pendiente(t_contexto* contexto, int id_segmento, uint32_t tamanio) {
    enviar_operacion(fd_memoria, CPU_GUARDAR_CONTEXTO);
    send(fd_memoria, &(contexto->pid), sizeof(uint32_t), 0);
    enviar_buffer(fd_memoria, &(contexto->registros), sizeof(t_registros));

    t_op_code respuesta_km = recibir_opcode_km();
    if (respuesta_km != RESP_OK) {
        log_error(logger_cpu, "PID: %d - Error al guardar contexto en KM (resp: %d)", contexto->pid, respuesta_km);
    }

    enviar_operacion(fd_kernel_dispatch, CPU_SYSCALL_MEM_ALLOC_PENDIENTE);
    send(fd_kernel_dispatch, &(contexto->pid), sizeof(uint32_t), 0);
    send(fd_kernel_dispatch, &id_segmento, sizeof(int), 0);
    send(fd_kernel_dispatch, &tamanio, sizeof(uint32_t), 0);

    log_info(logger_cpu, "PID: %d - Bloqueado esperando memoria para el segmento %d (tamaño %d)",
             contexto->pid, id_segmento, tamanio);
}

t_resultado_mem_alloc solicitar_mem_alloc(t_contexto* contexto, int id_segmento, uint32_t tamanio) {
    enviar_operacion(fd_kernel_dispatch, CPU_MEM_ALLOC);
    send(fd_kernel_dispatch, &(contexto->pid), sizeof(uint32_t), 0);
    send(fd_kernel_dispatch, &id_segmento, sizeof(int), 0);
    send(fd_kernel_dispatch, &tamanio, sizeof(uint32_t), 0);
    t_resultado_mem_alloc resultado = esperar_respuesta_mem(contexto);
    if (resultado == MEM_ALLOC_OK) {
        refrescar_tabla_segmentos(contexto);
    }
    return resultado;
}

bool solicitar_mem_free(t_contexto* contexto, int id_segmento) {
    enviar_operacion(fd_kernel_dispatch, CPU_MEM_FREE);
    send(fd_kernel_dispatch, &(contexto->pid), sizeof(uint32_t), 0);
    send(fd_kernel_dispatch, &id_segmento, sizeof(int), 0);
    bool ok = (esperar_respuesta_mem(contexto) == MEM_ALLOC_OK);
    if (ok) {
        refrescar_tabla_segmentos(contexto);
    }
    return ok;
}