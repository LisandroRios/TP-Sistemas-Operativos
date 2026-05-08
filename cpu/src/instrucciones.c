#include "instrucciones.h"
#include "mmu.h"


void ejecutar_noop(t_contexto* contexto) {
    int retardo = config_get_int_value(config_cpu, "RETARDO_RESPUESTA");
    //este tiempo de retardo es lo que hace esperar esta funcion (solo hace eso), y hay que configurarlo en el .config
    usleep(retardo * 1000);

    log_info(logger_cpu, "PID: %d - Ejecutando: NOOP", contexto->pid);
}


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


void ejecutar_mov_in(char* registro, t_contexto* contexto) {
    uint32_t direccion_logica = contexto->registros.SI;
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;
    uint32_t direccion_fisica = traducir_direccion(direccion_logica, tamaño_dato, contexto);

    if (direccion_fisica == (uint32_t)-1) {
        log_error(logger_cpu, "Error al traducir direccion logica %d. SEG_FAULT.", direccion_logica);
        return;
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: MOV_IN - Registro: %s - DF: %d", contexto->pid, registro, direccion_fisica);

    // TODO: comunicacion por socket con memoria
    // 1. Enviar a memoria: [PID, dir_fisica, tamaño_dato]
    // 2. Recibir valor leido
    // 3. Guardar en el registro
    // 4. Log obligatorio: "PID: %d - Acción: LEER - Dirección Física: %d - Valor: %d"
}

void ejecutar_mov_out(char* registro, t_contexto* contexto) {
    uint32_t direccion_logica = contexto->registros.DI;
    uint32_t tamaño_dato = es_registro_8bit(registro) ? 1 : 4;
    uint32_t direccion_fisica = traducir_direccion(direccion_logica, tamaño_dato, contexto);

    if(direccion_fisica == (uint32_t)-1) {
        log_error(logger_cpu, "Error al traducir direccion logica %d. SEG_FAULT.", direccion_logica);
        return;
    }

    void* ptr_registro = obtener_puntero_a_registro(contexto, registro);

    log_info(logger_cpu, "PID: %d - Ejecutando: MOV_OUT - %s - DF: %d - Tamaño: %d", contexto->pid, registro, direccion_fisica, tamaño_dato);

    // TODO: comunicacion por socket con memoria
    // 1. Leer valor del registro (1 o 4 bytes segun es_registro_8bit)
    // 2. Enviar a memoria: [PID, dir_fisica, tamaño_dato, valor]
    // 3. Log obligatorio: "PID: %d - Acción: ESCRIBIR - Dirección Física: %d - Valor: %d"
    /*
    if (es_registro_8bit(registro)){
        uint8_t valor = *((uint8_t*)ptr_registro);
        // enviar_escritura_a_memoria(direccion_fisica, &valor, tamaño_dato, contexto->pid);
    } else{
        uint32_t valor = *((uint32_t*)ptr_registro);
        // enviar_escritura_a_memoria(direccion_fisica, &valor, tamaño_dato, contexto->pid);
    }
    */
}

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


void ejecutar_sub(char* reg_destino, char* reg_origen, t_contexto* contexto){
    void* ptr_dest = obtener_puntero_a_registro(contexto, reg_destino);
    void* ptr_orig = obtener_puntero_a_registro(contexto, reg_origen);

    if (es_registro_8bit(reg_destino)) {
        *((uint8_t*)ptr_dest) -= *((uint8_t*)ptr_orig);
    } else {
        *((uint32_t*)ptr_dest) -= *((uint32_t*)ptr_orig);
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: SUB - %s %s", contexto->pid, reg_destino, reg_origen);
}


bool ejecutar_jnz(char* registro, char* nueva_instruccion, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor;

    // segun tamaño del registro
    if (es_registro_8bit(registro)) {
        valor = (uint32_t)*((uint8_t*)ptr);
    } else {
        valor = *((uint32_t*)ptr);
    }

    if (valor != 0) {
        contexto->registros.PC = (uint32_t)atoi(nueva_instruccion);
        log_info(logger_cpu, "PID: %d - Ejecutando: JNZ - %s %s (PC actualizado a %d)", 
                 contexto->pid, registro, nueva_instruccion, contexto->registros.PC);
        return true; // avisa que cambió el pc
    }

    return false; // no saltó
}


void ejecutar_copy_mem(char* reg_tamaño, t_contexto* contexto) {
    // El parámetro es un NOMBRE DE REGISTRO cuyo valor indica la cantidad de bytes a copiar
    void* ptr = obtener_puntero_a_registro(contexto, reg_tamaño);
    uint32_t tamaño;
    if (es_registro_8bit(reg_tamaño)) {
        tamaño = (uint32_t)*((uint8_t*)ptr);
    } else {
        tamaño = *((uint32_t*)ptr);
    }

    uint32_t df_origen = traducir_direccion(contexto->registros.SI, tamaño, contexto);
    uint32_t df_destino = traducir_direccion(contexto->registros.DI, tamaño, contexto);

    if (df_origen != (uint32_t)-1 && df_destino != (uint32_t)-1) {
        log_info(logger_cpu, "PID: %d - Ejecutando: COPY_MEM - Origen DF: %d - Destino DF: %d - Tamaño: %d",
                 contexto->pid, df_origen, df_destino, tamaño);
        // TODO: enviar_copy_a_memoria(df_origen, df_destino, tamaño, contexto->pid);
    }
}


void gestionar_syscalls(t_contexto* contexto, op_code motivo, char** partes){
    // Para syscalls, incrementamos el PC ANTES de enviar al kernel,
    // así cuando el proceso se reanude, continúe con la siguiente instrucción.
    // (Para EXIT no importa porque el proceso se termina)
    contexto->registros.PC++;

    log_info(logger_cpu, "PID: %d - Salida por Syscall: %s", contexto->pid, partes[0]);
    // entiendo que acá tendria que actualizar el PC (a menos que sea un salto)
    // por lo que el kernel deberia recibir el contexto actualizado para saber de donde reanudar
    devolver_al_kernel(contexto, motivo, partes);
}