#include "instrucciones.h"
#include "mmu.h"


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



// ─── NOOP ────────────────────────────────────────────────────────────────────
// Consume el tiempo del ciclo de instrucción usando RETARDO_RESPUESTA del config.
// El log "## PID: X - Ejecutando: NOOP" ya se emite en ciclo_de_instruccion().
void ejecutar_noop(t_contexto* contexto) {
    (void)contexto; // contexto se usa solo para el log, que ya está en ciclo_de_instruccion
    int retardo = config_get_int_value(config_cpu, "RETARDO_RESPUESTA");
    //este tiempo de retardo es lo que hace esperar esta funcion (solo hace eso), y hay que configurarlo en el .config
    usleep(retardo * 1000);

    log_info(logger_cpu, "PID: %d - Ejecutando: NOOP", contexto->pid);
}


// ─── SET ─────────────────────────────────────────────────────────────────────
// Asigna al registro el valor indicado.
// Retorna true si se modificó el PC (para que ciclo_de_instruccion no lo incremente).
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


// ─── SUM ─────────────────────────────────────────────────────────────────────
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


// ─── SUB ─────────────────────────────────────────────────────────────────────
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


// ─── JNZ ─────────────────────────────────────────────────────────────────────
// Si el valor del registro es distinto de 0, actualiza el PC.
// Retorna true si saltó (para omitir el PC++ del ciclo).
bool ejecutar_jnz(char* registro, char* nueva_instruccion, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = es_registro_8bit(registro) ?
                     (uint32_t)*((uint8_t*)ptr) :
                     *((uint32_t*)ptr);

    if (valor != 0) {
        contexto->registros.PC = (uint32_t)atoi(nueva_instruccion);
        return true; // indica que el PC fue modificado → no incrementar
    }
    return false;
}


// ─── Auxiliar: determinar qué Memory Stick tiene la dirección física ──────────
// Por ahora: modelo simplificado con un único Memory Stick (índice 0 de la lista).
// TODO (futuro): distribuir según rangos de dirección física cuando haya múltiples MSs.
static int obtener_fd_memory_stick(uint32_t direccion_fisica) {
    (void)direccion_fisica; // se usará cuando haya múltiples MSs

    pthread_mutex_lock(&mutex_memory_sticks);
    int cantidad = list_size(lista_memory_sticks);
    if (cantidad == 0) {
        pthread_mutex_unlock(&mutex_memory_sticks);
        return -1;
    }
    int* fd_heap = (int*)list_get(lista_memory_sticks, 0);
    int fd = *fd_heap;
    pthread_mutex_unlock(&mutex_memory_sticks);
    return fd;
}


// ─── MOV_IN ──────────────────────────────────────────────────────────────────
// Lee el valor en la dirección lógica apuntada por SI y lo almacena en el registro.
// Retorna true si hubo SEG_FAULT (devolver_al_kernel ya fue llamado).
bool ejecutar_mov_in(char* registro, t_contexto* contexto) {
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;

    bool sf = false;
    uint32_t df = traducir_direccion(contexto->registros.SI, tamaño_dato, contexto, &sf);
    if (sf) return true; // SEG_FAULT ya reportado

    int fd_ms = obtener_fd_memory_stick(df);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - MOV_IN: no hay Memory Sticks conectados", contexto->pid);
        return false; // no es un SEG_FAULT, es un error de infraestructura
    }

    // Pedir lectura al Memory Stick
    enviar_operacion(fd_ms, MSTICK_LEER);
    send(fd_ms, &(contexto->pid), sizeof(int), 0);
    send(fd_ms, &df, sizeof(uint32_t), 0);
    send(fd_ms, &tamaño_dato, sizeof(uint32_t), 0);

    // Recibir el valor leído
    uint32_t valor = 0;
    recv(fd_ms, &valor, tamaño_dato, MSG_WAITALL);

    // Log obligatorio del enunciado: "PID: <PID> - Acción: LEER - Dirección Física: <DF> - Valor: <VALOR>"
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


// ─── MOV_OUT ─────────────────────────────────────────────────────────────────
// Escribe el valor del registro en la dirección lógica apuntada por DI.
// Retorna true si hubo SEG_FAULT.
bool ejecutar_mov_out(char* registro, t_contexto* contexto) {
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;

    bool sf = false;
    uint32_t df = traducir_direccion(contexto->registros.DI, tamaño_dato, contexto, &sf);
    if (sf) return true;

    int fd_ms = obtener_fd_memory_stick(df);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - MOV_OUT: no hay Memory Sticks conectados", contexto->pid);
        return false;
    }

    // Leer el valor actual del registro
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = es_registro_8bit(registro) ?
                     (uint32_t)*((uint8_t*)ptr) :
                     *((uint32_t*)ptr);

    // Enviar escritura al Memory Stick
    enviar_operacion(fd_ms, MSTICK_ESCRIBIR);
    send(fd_ms, &(contexto->pid), sizeof(int), 0);
    send(fd_ms, &df, sizeof(uint32_t), 0);
    send(fd_ms, &tamaño_dato, sizeof(uint32_t), 0);
    send(fd_ms, &valor, tamaño_dato, 0);

    // Log obligatorio del enunciado
    log_info(logger_cpu, "PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Valor: %d",
             contexto->pid, df, valor);

    return false;
}


// ─── COPY_MEM ─────────────────────────────────────────────────────────────────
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

    int fd_ms = obtener_fd_memory_stick(df_origen);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - COPY_MEM: no hay Memory Sticks conectados", contexto->pid);
        return false;
    }

    void* buffer = malloc(tamaño);

    // Leer desde origen
    enviar_operacion(fd_ms, MSTICK_LEER);
    send(fd_ms, &(contexto->pid), sizeof(int), 0);
    send(fd_ms, &df_origen, sizeof(uint32_t), 0);
    send(fd_ms, &tamaño, sizeof(uint32_t), 0);
    recv(fd_ms, buffer, tamaño, MSG_WAITALL);

    log_info(logger_cpu, "PID: %d - Acción: LEER - Dirección Física: %d - Valor: (bloque %d bytes)",
             contexto->pid, df_origen, tamaño);

    // Escribir en destino
    int fd_ms_dest = obtener_fd_memory_stick(df_destino);
    if (fd_ms_dest < 0) {
        log_error(logger_cpu, "PID: %d - COPY_MEM: no hay Memory Sticks para destino", contexto->pid);
        free(buffer);
        return false;
    }
    enviar_operacion(fd_ms_dest, MSTICK_ESCRIBIR);
    send(fd_ms_dest, &(contexto->pid), sizeof(int), 0);
    send(fd_ms_dest, &df_destino, sizeof(uint32_t), 0);
    send(fd_ms_dest, &tamaño, sizeof(uint32_t), 0);
    send(fd_ms_dest, buffer, tamaño, 0);

    log_info(logger_cpu, "PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Valor: (bloque %d bytes)",
             contexto->pid, df_destino, tamaño);

    free(buffer);
    return false;
}


// ─── SYSCALLS ─────────────────────────────────────────────────────────────────
// Las syscalls no pueden resolverse en la CPU: desaloja el proceso,
// incrementa el PC (para que al reanudarse continúe con la siguiente instrucción)
// y notifica al Kernel Scheduler con el motivo y los parámetros de la syscall.
void gestionar_syscalls(t_contexto* contexto, op_code motivo, char** partes) {
    // Incrementar PC antes de devolver el contexto, así el Kernel sabe de dónde reanudar
    contexto->registros.PC++;

    log_info(logger_cpu, "PID: %d - Salida por Syscall: %s", contexto->pid, partes[0]);
    devolver_al_kernel(contexto, motivo, partes);
}