#include "instrucciones.h"
#include "mmu.h"
#include <utils/utils.h>


// -------------------------------------------------------------------------------
// ----------------------------- PARSER DE INSTRUCCIONES -------------------------
// -------------------------------------------------------------------------------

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
    if (strcmp(nombre, "MUTEX_CREATE") == 0) return MUTEX_CREATE_INS;
    if (strcmp(nombre, "MUTEX_LOCK") == 0) return MUTEX_LOCK_INS;
    if (strcmp(nombre, "MUTEX_UNLOCK") == 0) return MUTEX_UNLOCK_INS;
    if (strcmp(nombre, "MEM_ALLOC") == 0) return MEM_ALLOC;
    if (strcmp(nombre, "MEM_FREE") == 0) return MEM_FREE;
    if (strcmp(nombre, "SLEEP") == 0) return SLEEP;
    if (strcmp(nombre, "STDOUT") == 0) return STDOUT;
    if (strcmp(nombre, "STDIN") == 0) return STDIN;
    if (strcmp(nombre, "INIT_PROC") == 0) return INIT_PROC;
    if (strcmp(nombre, "EXIT") == 0) return EXIT;

    return OP_ERROR;
}

// ------------------ Auxiliares --------------------

bool es_registro_8bit(char* reg) {
    return (strcmp(reg, "AX") == 0 || strcmp(reg, "BX") == 0 ||
            strcmp(reg, "CX") == 0 || strcmp(reg, "DX") == 0);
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
// ---------------------------- EJECUCIÓN DE INSTRUCCIONES -----------------------
// -------------------------------------------------------------------------------

// NOOP
void ejecutar_noop(t_contexto* contexto) {
    (void)contexto; // contexto se usa solo para el log, que ya está en ciclo_de_instruccion
    int retardo = config_get_int_value(config_cpu, "RETARDO_RESPUESTA");
    //este tiempo de retardo es lo que hace esperar esta funcion (solo hace eso), y hay que configurarlo en el .config
    usleep(retardo * 1000);
    log_info(logger_cpu, "PID: %d - Ejecutando: NOOP", contexto->pid);
}


// SET
bool ejecutar_set(char* registro, char* valor_string, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = (uint32_t)atoi(valor_string);

    if (es_registro_8bit(registro)) { // registros de 1 byte: AX, BX, CX, DX
        *((uint8_t*)ptr) = (uint8_t)valor;
    } else { // registros de 4 bytes: PC, EAX, EBX, ECX, EDX, SI, DI
        *((uint32_t*)ptr) = valor;
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: SET - %s %s", contexto->pid, registro, valor_string);
    // si se modificó el PC, retorna true para que el ciclo no lo incremente
    return (strcmp(registro, "PC") == 0);
}


// SUM
void ejecutar_sum(char* reg_destino, char* reg_origen, t_contexto* contexto) {
    void* ptr_dest = obtener_puntero_a_registro(contexto, reg_destino);
    void* ptr_orig = obtener_puntero_a_registro(contexto, reg_origen);

    // dividido por tamaño de registro (1 byte vs 4 bytes)
    if (es_registro_8bit(reg_destino)) {
        *((uint8_t*)ptr_dest) += *((uint8_t*)ptr_orig);
    } else {
        *((uint32_t*)ptr_dest) += *((uint32_t*)ptr_orig);
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: SUM - %s %s", contexto->pid, reg_destino, reg_origen);
}


// SUB
void ejecutar_sub(char* reg_destino, char* reg_origen, t_contexto* contexto) {
    void* ptr_dest = obtener_puntero_a_registro(contexto, reg_destino);
    void* ptr_orig = obtener_puntero_a_registro(contexto, reg_origen);

    if (es_registro_8bit(reg_destino)) {
        *((uint8_t*)ptr_dest) -= *((uint8_t*)ptr_orig);
    } else {
        *((uint32_t*)ptr_dest) -= *((uint32_t*)ptr_orig);
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: SUB - %s %s", contexto->pid, reg_destino, reg_origen);
}


// JNZ
bool ejecutar_jnz(char* registro, char* nueva_instruccion, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    
    uint32_t valor = es_registro_8bit(registro) ?
                     (uint32_t)*((uint8_t*)ptr) :
                     *((uint32_t*)ptr);

    if (valor != 0) {
        contexto->registros.PC = (uint32_t)atoi(nueva_instruccion);
        return true; // indica que el PC fue modificado -> no incrementa
    }
    return false; // si incrementa
}

// Auxiliar: determinar qué Memory Stick tiene la dirección física, y a qué
// offset local dentro de ese stick corresponde (los sticks se direccionan
// desde 0 cada uno, la direccion_fisica es global sobre todos los sticks).
static int obtener_fd_memory_stick(uint32_t direccion_fisica, uint32_t* offset_local, uint32_t* disponible) {
    int fd = -1;
    pthread_mutex_lock(&mutex_memory_sticks);
    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_ms_conectado* ms = list_get(lista_memory_sticks, i);
        if (direccion_fisica >= ms->base && direccion_fisica < ms->base + ms->tamaño) {
            fd = ms->fd;
            *offset_local = direccion_fisica - ms->base;
            if (disponible != NULL) *disponible = ms->tamaño - *offset_local;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_memory_sticks);
    return fd;
}

// ------------------- INSTRUCCIONES DE MEMORIA --------------------
// Helpers de protocolo con el Memory Stick — encapsulan los sends repetidos.

static bool send_check(int fd, const void* buf, size_t len) {
    return send(fd, buf, len, MSG_NOSIGNAL) == (ssize_t)len;
}

static bool recv_check(int fd, void* buf, size_t len) {
    return recv(fd, buf, len, MSG_WAITALL) == (ssize_t)len;
}

// El Memory Stick con este fd se cayó a mitad de una operación: lo sacamos
// de la lista local de esta CPU para que ningún otro acceso (de este u otro
// proceso despachado más adelante en esta misma CPU) vuelva a intentar
// hablarle a un socket muerto.
static void marcar_memory_stick_caido(int fd_ms) {
    pthread_mutex_lock(&mutex_memory_sticks);
    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_ms_conectado* ms = list_get(lista_memory_sticks, i);
        if (ms->fd == fd_ms) {
            list_remove(lista_memory_sticks, i);
            free(ms);
            break;
        }
    }
    pthread_mutex_unlock(&mutex_memory_sticks);
    close(fd_ms);
}

// Solicita una lectura al MS y almacena el resultado en `buf` (debe tener al menos `tamaño` bytes).
// Si el MS se cayó a mitad de la operación, ya avisó al Kernel (memoria
// corrupta) y devuelve false: el llamador debe abortar el ciclo de
// instrucción igual que ante un SEG_FAULT.
static bool ms_leer(int fd_ms, uint32_t df, uint32_t tamaño, void* buf, t_contexto* contexto) {
    t_op_code op = MSTICK_LEER;
    bool ok = send_check(fd_ms, &op, sizeof(t_op_code))
           && send_check(fd_ms, &df, sizeof(uint32_t))
           && send_check(fd_ms, &tamaño, sizeof(uint32_t))
           && recv_check(fd_ms, buf, tamaño);

    if (!ok) {
        log_error(logger_cpu, "PID: %d - Memory Stick desconectado durante una lectura: memoria corrupta", contexto->pid);
        marcar_memory_stick_caido(fd_ms);
        devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, MOTIVO_MEMORIA_CORRUPTA, NULL);
    }
    return ok;
}

// Envía una escritura al MS con el valor apuntado por `buf` (`tamaño` bytes).
// Mismo contrato que ms_leer: false = memoria corrupta, ya notificado.
static bool ms_escribir(int fd_ms, uint32_t df, uint32_t tamaño, void* buf, t_contexto* contexto) {
    t_op_code op = MSTICK_ESCRIBIR;
    t_op_code resp;
    bool ok = send_check(fd_ms, &op, sizeof(t_op_code))
           && send_check(fd_ms, &df, sizeof(uint32_t))
           && send_check(fd_ms, &tamaño, sizeof(uint32_t))
           && send_check(fd_ms, buf, tamaño)
           && recv_check(fd_ms, &resp, sizeof(t_op_code))
           && resp == RESP_OK;

    if (!ok) {
        log_error(logger_cpu, "PID: %d - Memory Stick desconectado durante una escritura: memoria corrupta", contexto->pid);
        marcar_memory_stick_caido(fd_ms);
        devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, MOTIVO_MEMORIA_CORRUPTA, NULL);
    }
    return ok;
}

static bool leer_memoria_fisica(uint32_t df, uint32_t tamaño, void* buf, t_contexto* contexto) {
    uint32_t restante = tamaño;
    uint32_t dir_actual = df;
    uint32_t leido = 0;

    while (restante > 0) {
        uint32_t offset_local = 0, disponible = 0;
        int fd_ms = obtener_fd_memory_stick(dir_actual, &offset_local, &disponible);
        if (fd_ms == -1) {
            log_error(logger_cpu, "PID: %d - Dirección física %d fuera de los Memory Sticks conectados: memoria corrupta",
                      contexto->pid, dir_actual);
            devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, MOTIVO_MEMORIA_CORRUPTA, NULL);
            return false;
        }

        uint32_t a_leer = restante < disponible ? restante : disponible;
        if (!ms_leer(fd_ms, offset_local, a_leer, (char*)buf + leido, contexto)) {
            return false;
        }

        dir_actual += a_leer;
        leido      += a_leer;
        restante   -= a_leer;
    }
    return true;
}

static bool escribir_memoria_fisica(uint32_t df, uint32_t tamaño, void* buf, t_contexto* contexto) {
    uint32_t restante = tamaño;
    uint32_t dir_actual = df;
    uint32_t escrito = 0;

    while (restante > 0) {
        uint32_t offset_local = 0, disponible = 0;
        int fd_ms = obtener_fd_memory_stick(dir_actual, &offset_local, &disponible);
        if (fd_ms == -1) {
            log_error(logger_cpu, "PID: %d - Dirección física %d fuera de los Memory Sticks conectados: memoria corrupta",
                      contexto->pid, dir_actual);
            devolver_al_kernel(contexto, CPU_PROCESO_DESALOJADO, MOTIVO_MEMORIA_CORRUPTA, NULL);
            return false;
        }

        uint32_t a_escribir = restante < disponible ? restante : disponible;
        if (!ms_escribir(fd_ms, offset_local, a_escribir, (char*)buf + escrito, contexto)) {
            return false;
        }

        dir_actual += a_escribir;
        escrito    += a_escribir;
        restante   -= a_escribir;
    }
    return true;
}

// MOV_IN
// Lee el valor en la dirección lógica apuntada por SI y lo almacena en el registro.
// Retorna true si hubo SEG_FAULT (devolver_al_kernel ya fue llamado).
bool ejecutar_mov_in(char* registro, t_contexto* contexto) {
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;

    bool sf = false;
    uint32_t df = traducir_direccion(contexto->registros.SI, tamaño_dato, contexto, &sf);
    if (sf) return true; // ya había SEG_FAULT 

    uint32_t valor = 0;
    if (!leer_memoria_fisica(df, tamaño_dato, &valor, contexto)) {
        return true; // memoria corrupta, ya se avisó al Kernel
    }

    // Log obligatorio
    log_info(logger_cpu, "PID: %d - Acción: LEER - Dirección Física: %d - Valor: %d",
             contexto->pid, df, valor);

    // Guardar en el registro destino
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    if (es_registro_8bit(registro))
        *((uint8_t*)ptr)  = (uint8_t)valor;
    else
        *((uint32_t*)ptr) = valor;

    return false;
}


// MOV_OUT
// Escribe el valor del registro en la dirección lógica apuntada por DI.
// Retorna true si hubo SEG_FAULT.
bool ejecutar_mov_out(char* registro, t_contexto* contexto) {
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;

    bool sf = false;
    uint32_t df = traducir_direccion(contexto->registros.DI, tamaño_dato, contexto, &sf);
    if (sf) return true; // ya había SEG_FAULT 

    // Leer el valor actual del registro
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = es_registro_8bit(registro) ?
                     (uint32_t)*((uint8_t*)ptr) :
                     *((uint32_t*)ptr);

    if (!escribir_memoria_fisica(df, tamaño_dato, &valor, contexto)) {
        return true; // memoria corrupta, ya se avisó al Kernel
    }

    // Log obligatorio
    log_info(logger_cpu, "PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Valor: %d",
             contexto->pid, df, valor);

    return false;
}


// COPY_MEM
// Copia tamaño bytes desde SI (origen) hacia DI (destino).
// El parámetro reg_tamaño es el NOMBRE del registro que contiene la cantidad de bytes.
// Retorna true si hubo SEG_FAULT en alguna de las dos traducciones.
bool ejecutar_copy_mem(char* reg_tamaño, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, reg_tamaño);
    uint32_t tamaño = es_registro_8bit(reg_tamaño) ?
                      (uint32_t)*((uint8_t*)ptr) :
                      *((uint32_t*)ptr);

    bool sf_origen = false, sf_destino = false;
    uint32_t df_origen  = traducir_direccion(contexto->registros.SI, tamaño, contexto, &sf_origen);
    if (sf_origen) return true;

    uint32_t df_destino = traducir_direccion(contexto->registros.DI, tamaño, contexto, &sf_destino);
    if (sf_destino) return true;

    void* buffer = malloc(tamaño);

    if (!leer_memoria_fisica(df_origen, tamaño, buffer, contexto)) {
        free(buffer);
        return true; // memoria corrupta, ya se avisó al Kernel
    }
    log_info(logger_cpu, "PID: %d - Acción: LEER - Dirección Física: %d - Valor: (bloque %d bytes)",
             contexto->pid, df_origen, tamaño);

    // Escribir en destino
    if (!escribir_memoria_fisica(df_destino, tamaño, buffer, contexto)) {
        free(buffer);
        return true; // memoria corrupta, ya se avisó al Kernel
    }
    log_info(logger_cpu, "PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Valor: (bloque %d bytes)",
             contexto->pid, df_destino, tamaño);

    free(buffer);
    return false;
}

// Syscalls
void gestionar_syscalls(t_contexto* contexto, t_op_code motivo_op, char** partes) {
    // no se resuelven en CPU.
    // incrementar PC antes de devolver el contexto, así el Kernel sabe de dónde reanudar
    contexto->registros.PC++;
    log_info(logger_cpu, "PID: %d - Salida por Syscall: %s", contexto->pid, partes[0]);

    uint32_t motivo = (strcmp(partes[0], "EXIT") == 0) ? MOTIVO_EXIT : 0;
    devolver_al_kernel(contexto, motivo_op, motivo, partes);
}