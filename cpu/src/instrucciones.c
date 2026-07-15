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
static int obtener_fd_memory_stick(uint32_t direccion_fisica, uint32_t* offset_local) {
    int fd = -1;
    pthread_mutex_lock(&mutex_memory_sticks);
    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_ms_conectado* ms = list_get(lista_memory_sticks, i);
        if (direccion_fisica >= ms->base && direccion_fisica < ms->base + ms->tamaño) {
            fd = ms->fd;
            *offset_local = direccion_fisica - ms->base;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_memory_sticks);
    return fd;
}

// ------------------- INSTRUCCIONES DE MEMORIA --------------------
// Helpers de protocolo con el Memory Stick — encapsulan los sends repetidos.

// Solicita una lectura al MS y almacena el resultado en `buf` (debe tener al menos `tamaño` bytes).
static void ms_leer(int fd_ms, uint32_t df, uint32_t tamaño, void* buf) {
    enviar_operacion(fd_ms, MSTICK_LEER);
    send(fd_ms, &df,     sizeof(uint32_t), 0);
    send(fd_ms, &tamaño, sizeof(uint32_t), 0);
    recv(fd_ms, buf, tamaño, MSG_WAITALL);
}

// Envía una escritura al MS con el valor apuntado por `buf` (`tamaño` bytes).
static void ms_escribir(int fd_ms, uint32_t df, uint32_t tamaño, void* buf) {
    enviar_operacion(fd_ms, MSTICK_ESCRIBIR);
    send(fd_ms, &df,     sizeof(uint32_t), 0);
    send(fd_ms, &tamaño, sizeof(uint32_t), 0);
    send(fd_ms, buf, tamaño, 0);

    t_op_code resp;
    recv(fd_ms, &resp, sizeof(t_op_code), MSG_WAITALL);
}

// MOV_IN
// Lee el valor en la dirección lógica apuntada por SI y lo almacena en el registro.
// Retorna true si hubo SEG_FAULT (devolver_al_kernel ya fue llamado).
bool ejecutar_mov_in(char* registro, t_contexto* contexto) {
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;

    bool sf = false;
    uint32_t df = traducir_direccion(contexto->registros.SI, tamaño_dato, contexto, &sf);
    if (sf) return true; // ya había SEG_FAULT 

    uint32_t offset_local = 0;
    int fd_ms = obtener_fd_memory_stick(df, &offset_local);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - MOV_IN: no hay Memory Sticks conectados", contexto->pid);
        return false; // no es un SEG_FAULT, es un error de infraestructura
    }

    uint32_t valor = 0;
    ms_leer(fd_ms, offset_local, tamaño_dato, &valor);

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

    uint32_t offset_local = 0;
    int fd_ms = obtener_fd_memory_stick(df, &offset_local);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - MOV_OUT: no hay Memory Sticks conectados", contexto->pid);
        return false;
    }

    // Leer el valor actual del registro
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = es_registro_8bit(registro) ?
                     (uint32_t)*((uint8_t*)ptr) :
                     *((uint32_t*)ptr);

    ms_escribir(fd_ms, offset_local, tamaño_dato, &valor);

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

    uint32_t offset_origen = 0;
    int fd_ms = obtener_fd_memory_stick(df_origen, &offset_origen);
    if (fd_ms < 0) {
        log_error(logger_cpu, "PID: %d - COPY_MEM: no hay Memory Sticks conectados", contexto->pid);
        return false;
    }

    void* buffer = malloc(tamaño);

    ms_leer(fd_ms, offset_origen, tamaño, buffer);
    log_info(logger_cpu, "PID: %d - Acción: LEER - Dirección Física: %d - Valor: (bloque %d bytes)",
             contexto->pid, df_origen, tamaño);

    // Escribir en destino
    uint32_t offset_destino = 0;
    int fd_ms_dest = obtener_fd_memory_stick(df_destino, &offset_destino);
    if (fd_ms_dest < 0) {
        log_error(logger_cpu, "PID: %d - COPY_MEM: no hay Memory Sticks para destino", contexto->pid);
        free(buffer);
        return false;
    }
    ms_escribir(fd_ms_dest, offset_destino, tamaño, buffer);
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