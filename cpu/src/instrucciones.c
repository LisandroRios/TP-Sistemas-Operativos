#include "instrucciones.h"
#include "mmu.h"


void ejecutar_noop(t_contexto* contexto) {
    int retardo = config_get_int_value(config_cpu, "RETARDO_RESPUESTA");
    //este tiempo de retardo es lo que hace esperar esta funcion (solo hace eso), y hay que configurarlo en el .config
    usleep(retardo * 1000);

    log_info(logger_cpu, "PID: %d - Ejecutando: NOOP", contexto->pid);
}


void ejecutar_set(char* registro, char* valor_string, t_contexto* contexto) {
    void* ptr = obtener_puntero_a_registro(contexto, registro);
    uint32_t valor = (uint32_t)atoi(valor_string);

    if (strlen(registro) == 2) { // registros de 1 byte 
        *((uint8_t*)ptr) = (uint8_t)valor;
    } else { // registros de 4 bytes 
        *((uint32_t*)ptr) = valor;
    }
    
    log_info(logger_cpu, "PID: %d - Ejecutando: SET - %s %s", contexto->pid, registro, valor_string);
}


void ejecutar_mov_in(char* registro, t_contexto* contexto) {
    uint32_t direccion_logica = (uint32_t)contexto->registros.SI; 
    uint32_t direccion_fisica = traducir_direccion(direccion_logica, contexto);
    if (direccion_fisica == (uint32_t)-1) {
        log_error(logger_cpu, "Error al traducir direccion logica %d. Finalizando proceso.", direccion_logica);
        devolver_al_kernel(contexto, MEM_MEMORIA_CORRUPTA, NULL);
        return;
    }
    log_info(logger_cpu, "PID: %d - Ejecutando: MOV_IN - Registro: %s - DF: %d", contexto->pid, registro, direccion_fisica);
    // falta la comunicacion por socket con memoria
}

void ejecutar_mov_out(char* registro, t_contexto* contexto) {
    uint32_t direccion_logica = (uint32_t)contexto->registros.DI;
    uint32_t direccion_fisica = traducir_direccion(direccion_logica, contexto);
    if(direccion_fisica == (uint32_t)-1) {
        log_error(logger_cpu, "Error al traducir direccion logica %d. Finalizando proceso.", direccion_logica);
        devolver_al_kernel(contexto, MEM_MEMORIA_CORRUPTA, NULL);
        return;
    }
    void* ptr_registro = obtener_puntero_a_registro(contexto, nombre_registro);
    int tamaño = (strlen(nombre_registro) == 2) ? 1 : 4;
    log_info(logger_cpu, "PID: %d - Ejecutando: MOV_OUT - %s - DF: %d - Tamaño: %d", contexto->pid, registro, direccion_fisica, tamaño);
    /*Segun lo q vi, acá deberia ir lo de mandar paquetes. tengo q mandar a memoria: [PID, dir fisica, tam, valor del registro]
    if (tamaño == 1){
        uint8_t valor = *((uint8_t*)ptr_registro);
        enviar_escritura_a_memoria(direccion_fisica, valor, contexto->pid);
    } else{
        uint32_t valor = *((uint32_t*)ptr_registro);
        enviar_escritura_a_memoria(direccion_fisica, valor, contexto->pid);     
    } */
}

void ejecutar_sum(char* reg_destino, char* reg_origen, t_contexto* contexto) {
    void* ptr_dest = obtener_puntero_a_registro(contexto, reg_destino);
    void* ptr_orig = obtener_puntero_a_registro(contexto, reg_origen);

    // está dividido por registro (1 byte - 4 bytes)
    if (strlen(reg_destino) == 2) {
        *((uint8_t*)ptr_dest) += *((uint8_t*)ptr_orig);
    } else {
        *((uint32_t*)ptr_dest) += *((uint32_t*)ptr_orig);
    }

    log_info(logger_cpu, "PID: %d - Ejecutando: SUM - %s %s", contexto->pid, reg_destino, reg_origen);
}


void ejecutar_sub(char* reg_destino, char* reg_origen, t_contexto* contexto){
    void* ptr_dest = obtener_puntero_a_registro(contexto, reg_destino);
    void* ptr_orig = obtener_puntero_a_registro(contexto, reg_origen);

    if (strlen(reg_destino) == 2) {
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
    if (strlen(registro) == 2) {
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


void ejecutar_copy_mem(char* tamaño, t_contexto* contexto){ //al pp este tamaño
    uint32_t df_origen = traducir_direccion(contexto->registros.SI, contexto);
    uint32_t df_destino = traducir_direccion(contexto->registros.DI, contexto);
    if (df_origen != -1 && df_destino != 1) {
        log_info(logger_cpu, "PID: %d - Ejecutando: COPY_MEM - Origen DF: %d - Destino DF: %d", contexto->pid, df_origen, df_destino);
        //me falta enviar_copy_a_memoria(df_origen, df_destino, contexto->pid);
    }
}


void gestionar_syscalls(t_contexto* contexto, t_op_code motivo, char** partes){
    log_info(logger_cpu, "PID: %d - Salida por Syscall: %s", contexto->pid, partes[0]);
    // entiendo que acá tendria que actualizar el PC (a menos que sea un salto)
    // por lo que el kernel deberia recibir el contexto actualizado para saber de donde reanudar
    devolver_al_kernel(contexto, motivo, partes);
}