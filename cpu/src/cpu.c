#include "cpu.h"
#include "instrucciones.h"
#include <utils/utils.c>
#include <commons/string.h>


t_log* logger_cpu;
t_config* config_cpu;
char* cpu_id;
int fd_memoria;
int fd_kernel_dispatch;
t_list* lista_memory_sticks;
pthread_mutex_t mutex_memory_sticks;
bool interrupcion_pendiente = false;
pthread_mutex_t mutex_interrupcion = PTHREAD_MUTEX_INITIALIZER;



void inicializar_cpu(char* config_path, char* id) {
    cpu_id = strdup(id);
    config_cpu = config_create(config_path);
    logger_cpu = log_create("cpu.log", cpu_id, true, LOG_LEVEL_INFO);
    lista_memory_sticks = list_create();
    pthread_mutex_init(&mutex_memory_sticks, NULL);
}


void conectar_servidores() {
    //conexion a kernel memory
    char* ip_memoria = config_get_string_value(config_cpu, "IP_KERNEL_MEMORY");
    char* puerto_memoria = config_get_string_value(config_cpu, "PUERTO_KERNEL_MEMORY");
    fd_memoria = crear_conexion(ip_memoria, puerto_memoria);
    if (fd_memoria != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Memory");
        enviar_operacion(fd_memoria, HANDSHAKE_CPU);
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Memory");
    }

    //conexion a kernel scheduler
    char* ip_kernel = config_get_string_value(config_cpu, "IP_KERNEL_SCHEDULER");
    char* puerto_kernel = config_get_string_value(config_cpu, "PUERTO_KERNEL_SCHEDULER");
    fd_kernel_dispatch = crear_conexion(ip_kernel, puerto_kernel);

    if (fd_kernel_dispatch != -1) {
        log_info(logger_cpu, "## Conectado a Kernel Scheduler");
        //Esto es para identificar el numero de cpu, es lo que le pido al kernel. cuando lo tengan hecho, probar.
/*        int id_recibido;
        if (recv(fd_kernel_dispatch, &id_recibido, sizeof(int), 0) > 0){
            free(cpu_id);
            cpu_id = string_from_format("CPU_%d", id_recibido);
            log_info(logger_cpu, "Handshake exitoso. Ahora soy la instancia: %s", cpu_id);
        }---------------*/
    } else {
        log_error(logger_cpu, "Error al conectar con Kernel Scheduler");
    }
}


// Conexion de los memory sticks
void* escuchar_kernel_memory(void* arg) {
    while(1) {
        t_op_code codigo;
        // validacion de conexion
        if (recv(fd_memoria, &codigo, sizeof(t_op_code), 0) <= 0) {
            log_error(logger_cpu, "Se perdió la conexión con Kernel Memory");
            break;
        }

        if(codigo == NUEVO_MEMORY_STICK) {
            char* ip = recibir_string(fd_memoria);
            char* puerto = recibir_string(fd_memoria);
            int fd_ms = crear_conexion(ip, puerto);
            
            if(fd_ms >= 0) {
                enviar_operacion(fd_ms, HANDSHAKE_CPU);
                log_info(logger_cpu, "## Conectado a Memory Stick en %s:%s", ip, puerto);
                
                int* fd_heap = malloc(sizeof(int));
                *fd_heap = fd_ms;
                
                pthread_mutex_lock(&mutex_memory_sticks);
                list_add(lista_memory_sticks, fd_heap);
                pthread_mutex_unlock(&mutex_memory_sticks);
            }
            free(ip); 
            free(puerto);
        }
    }
    return NULL;
}


void* obtener_puntero_a_registro(t_contexto* contexto, char* nombre_registro){
    if (strcmp(nombre_registro, "PC") == 0) return &(contexto -> registros.PC);
    if (strcmp(nombre_registro, "AX") == 0) return &(contexto -> registros.AX);
    if (strcmp(nombre_registro, "BX") == 0) return &(contexto -> registros.BX);
    if (strcmp(nombre_registro, "CX") == 0) return &(contexto -> registros.CX);
    if (strcmp(nombre_registro, "DX") == 0) return &(contexto -> registros.DX);
    if (strcmp(nombre_registro, "EAX") == 0) return &(contexto -> registros.EAX);
    if (strcmp(nombre_registro, "EBX") == 0) return &(contexto -> registros.EBX);
    if (strcmp(nombre_registro, "ECX") == 0) return &(contexto -> registros.ECX);
    if (strcmp(nombre_registro, "EDX") == 0) return &(contexto -> registros.EDX);
    if (strcmp(nombre_registro, "SI") == 0) return &(contexto -> registros.SI);
    if (strcmp(nombre_registro, "DI") == 0) return &(contexto -> registros.DI);
    return NULL;
}
// -------------------------------------------------------------------------------
// ----------------------------- PARSER DE INSTRUCCIONES -------------------------
// -------------------------------------------------------------------------------
void decode(char* instruccion_raw, t_contexto* contexto) {
    char** partes = string_split(instruccion_raw, " ");
    char* nombre_instruccion = partes[0];

    log_info(logger_cpu, "PID: %d - Ejecutando: %s - %s %s", contexto -> pid, nombre_instruccion, partes[1] ? partes[1] : "", partes[2] ? partes[2] : "");

    // tengo que hacer el switch para llamar a execute (las demas funciones)

    string_array_destroy(partes);
}
//traductor para el switch
t_instruccion_code string_to_enum(char* nombre) {
    //instrucciones
    if (strcmp(nombre, "NOOP") == 0) return NOOP;
    if (strcmp(nombre, "SET") == 0) return SET;
    if (strcmp(nombre, "MOV_IN") == 0) return MOV_IN;
    if (strcmp(nombre, "MOV_OUT") == 0) return MOV_OUT;
    if (strcmp(nombre, "SUM") == 0) return SUM;
    if (strcmp(nombre, "SUB") == 0) return SUB;
    if (strcmp(nombre, "JNZ") == 0) return JNZ;
    if (strcmp(nombre, "COPY_MEM") == 0) return COPY_MEM;
    //syscalls
    if (strcmp(nombre, "MUTEX_CREATE") == 0) return MUTEX_CREATE;
    if (strcmp(nombre, "MUTEX_LOCK") == 0) return MUTEX_LOCK;
    if (strcmp(nombre, "MUTEX_UNLOCK") == 0) return MUTEX_UNLOCK;
    if (strcmp(nombre, "MEM_ALLOC") == 0) return MEM_ALLOC;
    if (strcmp(nombre, "MEM_FREE") == 0) return MEM_FREE;
    if (strcmp(nombre, "SLEEP") == 0) return SLEEP;
    if (strcmp(nombre, "STDOUT") == 0) return STDOUT;
    if (strcmp(nombre, "STDIN") == 0) return STDIN;
    if (strcmp(nombre, "INIT_PROC") == 0) return INIT_PROC;
    if (strcmp(nombre, "EXIT") == 0) return EXIT;

    return OP_ERROR;
}

void execute(t_instruccion_code codigo, char** partes, t_contexto* contexto) {
    codigo = string_to_enum(partes[0]);
    bool modifico_pc = false;

    switch (codigo) {
        // instrucciones que resuelve la CPU
        case NOOP: ejecutar_noop(contexto); break;
        case SET:  ejecutar_set(partes[1], partes[2], contexto); break;
        case SUM:  ejecutar_sum(partes[1], partes[2], contexto); break;
        case SUB:  ejecutar_sub(partes[1], partes[2], contexto); break;
        case JNZ:  modifico_pc = ejecutar_jnz(partes[1], partes[2], contexto); break;

        // instrucciones de memoria (falta MMU para implementar)
        case MOV_IN:   ejecutar_mov_in(partes[1], contexto); break;
        case MOV_OUT:  ejecutar_mov_out(partes[1], contexto); break;
        case COPY_MEM: ejecutar_copy_mem(partes[1], contexto); break;

        // syscalls -> todas desalojan la CPU
        case MUTEX_CREATE:
        case MUTEX_LOCK:
        case MUTEX_UNLOCK:
        case MEM_ALLOC:
        case MEM_FREE:
        case SLEEP:
        case STDOUT:
        case STDIN:
        case INIT_PROC:
        case EXIT:
            gestionar_syscalls(contexto, (t_op_code)codigo, partes);
            modifico_pc = true; // para q no incremente el pc, si el kernel lo maneja
            break;

        default:
            log_error(logger_cpu, "Instrucción desconocida: %s", partes[0]);
            break;
        }

    if (!modifico_pc) {
        contexto -> registros.PC++;
    }
}

void devolver_al_kernel(t_contexto* contexto, t_op_code motivo, char** partes){
    t_paquete* paquete = crear_paquete();
    paquete->codigo_operacion = motivo;

    agregar_a_paquete(paquete, &(contexto->pid), sizeof(int));
    agregar_a_paquete(paquete, &(contexto->pid), sizeof(t_registros));

    if (partes != NULL) {
        int i = 1;
        while (partes[i] != NULL) {
            agregar_a_paquete(paquete, partes[i], strlen(partes[i] + 1));
            i++;
        }
    }

    enviar_paquete(paquete, fd_kernel_dispatch);
    eliminar_paquete(paquete);
    log_info(logger_cpu, "PID: %d - Contexto devuelto al kernel por motivo: %d", contexto->pid, motivo);
}


void ciclo_de_instruccion(t_contexto* contexto) {
    bool proceso_activo = true;

    while(proceso_activo) {
        char* instruccion_raw = fetch(contexto); // 1) pido instruccion a la memoria (fetch)
        if(instruccion_raw == NULL) {
            log_error(logger_cpu, "Error al obtener instrucción. Finalizando proceso.");
            break;
        }

        char** partes = string_split(instruccion_raw, " "); // 2) decodificarr la instruccion (decode)
        t_instruccion_code codigo = string_to_enum(partes[0]);
        if (codigo == OP_ERROR) {
            log_error(logger_cpu, "Instrucción desconocida: %s. Finalizando proceso.", partes[0]);
            string_array_destroy(partes);
            break;
        }
        
        execute(codigo, partes, contexto); // 3) ejecutar la instruccion (execute)

        if (hay_interrupcion()) { // 4) verificar si hay interrupciones o quantum (checkInterrupt)
            log_info(logger_cpu, "## Interrupcion recibida. Devolviendo proceso al kernel.");
            pthread_mutex_lock(&mutex_interrupcion);
            interrupcion_pendiente = false;
            pthread_mutex_unlock(&mutex_interrupcion);
            devolver_al_kernel(contexto, INTERRUPCION, NULL);
            proceso_activo = false;
        }
        // limpieza general
        if (codigo == EXIT) { // si la instruccion es EXIT, finaliza el proceso
            proceso_activo = false;
        }  
        free(instruccion_raw);
        string_array_destroy(partes);
    }
}

bool hay_interrupcion() {
    bool resultado;
    pthread_mutex_lock(&mutex_interrupcion);
    resultado = interrupcion_pendiente;
    pthread_mutex_unlock(&mutex_interrupcion);
    return resultado;
} 

void* hilo_escucha_interrupciones(void* arg){
    int socket_interrupt = *(int*)arg;

    while(1){
        t_op_code cod_op;

        if (recv(socket_interrupt, &cod_op, sizeof(t_op_code), MSG_WAITALL) > 0) {
            if (cod_op == INTERRUPCION) {
                pthread_mutex_lock(&mutex_interrupcion);
                interrupcion_pendiente = true;
                pthread_mutex_unlock(&mutex_interrupcion);
                log_info(logger_cpu, "## Interrupción recibida del kernel.");
            }
            else {
                log_error(logger_cpu, "Se perdió la conexion de interrupciones con el kernel.");
                break;
            }
        }
    }

    return NULL;
}


char* fetch(t_contexto* contexto) {
    log_info(logger_cpu, "## PID: %d - FETCH - Program Counter: %d", contexto->pid, contexto->registros.PC);
    // le pido la instruccion al kernel memory, mandando el pid y el pc.
    enviar_operacion(fd_memoria, SOLICITAR_INSTRUCCION);
    send(fd_memoria, &(contexto->pid), sizeof(int), 0);
    send(fd_memoria, &(contexto->registros.PC), sizeof(uint32_t), 0);
    // supongo q aca me quedo esperando hasta que me manden la instruccion, con el delay que puse en el .config
    // recibo la instruccion.
    char* instruccion = recibir_string(fd_memoria);
    if (instruccion == NULL) {
        log_error(logger_cpu, "Error al recibir instrucción del Kernel Memory");
    } else {
        log_info(logger_cpu, "Instrucción recibida: %s", instruccion);
    }
    return instruccion;
}