#include <utils/utils.h>
#include <main.h>


int main(int argc, char* argv[]) {
    // argv[1] = path al config
    // argv[2] = tipo de IO (STDIN, STDOUT, SLEEP)


    if(argc < 3) {
    printf("Uso: ./io [config] [SLEEP|STDIN|STDOUT]\n");
    return 1;
    }


    // 2. Leer config
    t_config* config = config_create(argv[1]);
    char* ip_scheduler     = config_get_string_value(config, "IP_KERNEL_SCHEDULER");
    char* puerto_scheduler = config_get_string_value(config, "PUERTO_KERNEL_SCHEDULER");
    char* nivel_log = config_get_string_value(config, "LOG_LEVEL");

    
    logger = log_create("io.log", argv[2], 1, log_level_from_string(nivel_log));

    // 3. Conectarse al Scheduler
    int socketScheduler = crear_conexion(ip_scheduler, puerto_scheduler);
    if(socketScheduler < 0) {
        log_error(logger, "No se pudo conectar al Scheduler");
        return -1;
    }
    log_info(logger, "## Conectado a Kernel Scheduler");

    // Handshake: le avisamos al Scheduler que somos un módulo IO
    // (usa realizarHandshake, que espera y consume el HANDSHAKE_OK de respuesta;
    // si no se lee esa respuesta acá, queda pendiente en el socket y desalinea
    // en 1 campo todas las lecturas siguientes del loop principal)
    if (realizarHandshake(socketScheduler, HANDSHAKE_IO, logger) < 0) {
        log_error(logger, "Fallo el handshake con el Scheduler");
        return -1;
    }

    // También le mandamos el tipo (SLEEP, STDIN o STDOUT)
    // para que el Scheduler sepa qué tipo de IO somos
    // y pueda guardar nuestro socket en la variable correcta
    t_op_code tipoIO;
    if(strcmp(argv[2], "SLEEP") == 0)       tipoIO = SCHED_IO_SLEEP;
    else if(strcmp(argv[2], "STDIN") == 0)  tipoIO = SCHED_IO_STDIN;
    else if(strcmp(argv[2], "STDOUT") == 0) tipoIO = SCHED_IO_STDOUT;
    send(socketScheduler, &tipoIO, sizeof(t_op_code), MSG_NOSIGNAL);


    // 5. Quedarse esperando órdenes del Scheduler
    while(1) {
        int orden = recibir_operacion(socketScheduler);
        if(orden < 0) {
            log_error(logger, "Se perdio la conexion con el Scheduler");
            break;
        }
         // Recibir el PID del proceso que está haciendo la IO
        u_int32_t pid;
        recv(socketScheduler, &pid, sizeof(u_int32_t), MSG_WAITALL);
        // Log obligatorio del enunciado
        log_info(logger, "## PID: %d - Inicio de IO", pid);

        // Ejecutar la operación correspondiente según el tipo de orden
        void* stdinBuffer = NULL;
        u_int32_t stdinCantidad = 0;
        switch(orden) {
            case SCHED_IO_SLEEP:
                ejecutar_sleep(socketScheduler, pid);
                break;
            case SCHED_IO_STDIN:
                ejecutar_stdin(socketScheduler, pid, &stdinBuffer, &stdinCantidad);
                break;
            case SCHED_IO_STDOUT:
                ejecutar_stdout(socketScheduler, pid);
                break;
            default:
                log_warning(logger, "Operacion desconocida: %d", orden);
                break;
        }


        // Log obligatorio del enunciado
        log_info(logger, "## PID: %d - Fin de IO", pid);

        // Avisarle al Scheduler que terminamos la IO
        // El Scheduler usa esto para mover el proceso de BLOCK a READY
        enviar_operacion(socketScheduler, IO_FIN_OPERACION);
        send(socketScheduler, &pid, sizeof(u_int32_t), MSG_NOSIGNAL);

        // El buffer de STDIN se manda DESPUES de IO_FIN_OPERACION+pid: el Scheduler
        // (manejarFinIO) lee primero el opcode y el pid, y recien despues el buffer.
        if (orden == SCHED_IO_STDIN) {
            enviar_buffer(socketScheduler, stdinBuffer, stdinCantidad);
            free(stdinBuffer);
        }
    }


    liberar_conexion(socketScheduler);
    config_destroy(config);
    return 0;
}

// El scheduler nos manda cuánto tiempo dormir
// Nosotros dormimos ese tiempo y listo
void ejecutar_sleep(int socketScheduler, u_int32_t pid) {
    
    // Recibir el tiempo en milisegundos que manda el scheduler
    u_int32_t tiempo_ms;
    recv(socketScheduler, &tiempo_ms, sizeof(u_int32_t), MSG_WAITALL);
    
    // Log obligatorio del enunciado
    log_info(logger, "## PID: %d - Haciendo sleep por %d milisegundos.", pid, tiempo_ms);
    
    // usleep recibe microsegundos, entonces multiplicamos por 1000
    // 1 milisegundo = 1000 microsegundos
    usleep(tiempo_ms * 1000);
}

// ========== STDIN ==========
// El scheduler nos dice cuántos bytes leer del teclado
// Nosotros leemos y devolvemos el buffer por parametro: el llamador (main) es
// quien lo manda, DESPUES de avisar IO_FIN_OPERACION+pid, para no desalinear
// la lectura que hace el Scheduler del lado de manejarFinIO.
void ejecutar_stdin(int socketScheduler, u_int32_t pid, void** buffer_out, u_int32_t* cantidad_out) {

    // Recibir cuántos bytes tiene que leer el usuario
    u_int32_t cantidad;
    recv(socketScheduler, &cantidad, sizeof(u_int32_t), MSG_WAITALL);

    // Log obligatorio del enunciado
    log_info(logger, "## PID: %d - Ingrese %d caracteres:", pid, cantidad);

    // Crear un buffer del tamaño exacto, inicializado en \0
    // Si el usuario escribe menos caracteres de los pedidos,
    // el resto queda en \0 como pide el enunciado
    char* buffer = malloc(cantidad);
    memset(buffer, '\0', cantidad);

    // Leer una línea completa del teclado
    // getline reserva memoria sola y lee hasta que el usuario aprieta Enter
    char* linea = NULL;
    size_t len = 0;
    if(getline(&linea, &len, stdin) == -1) {
        // EOF o error en stdin: devolvemos el buffer vacio (ya esta en \0)
        // en vez de crashear con strlen(NULL).
        log_error(logger, "PID: %d - No se pudo leer de STDIN (EOF o error)", pid);
        free(linea);
        *buffer_out = buffer;
        *cantidad_out = cantidad;
        return;
    }

    // Calcular cuántos caracteres escribió el usuario
    int leido = strlen(linea);

    // Sacar el \n que agrega el Enter al final
    if(leido > 0 && linea[leido-1] == '\n') leido--;

    // Si el usuario escribió más de lo pedido, cortamos
    // Si escribió menos, copiamos solo lo que escribió (el resto queda en \0)
    int a_copiar = leido < cantidad ? leido : cantidad;
    memcpy(buffer, linea, a_copiar);
    free(linea);

    *buffer_out = buffer;
    *cantidad_out = cantidad;
}

// ========== STDOUT ==========
// El scheduler nos manda bytes para imprimir en pantalla
// Nosotros los imprimimos y avisamos que terminamos
void ejecutar_stdout(int socketScheduler, u_int32_t pid) {
    
    // Recibir el contenido que manda el scheduler
    // recibir_buffer recibe primero el tamaño y después los datos
    u_int32_t tamanio;
    void* contenido = recibir_buffer(&tamanio, socketScheduler);
    
    // Los bytes que recibimos no tienen terminador de string
    // Le agregamos un \0 al final para poder imprimirlo con log_info
    char* texto = malloc(tamanio + 1);
    memcpy(texto, contenido, tamanio);
    texto[tamanio] = '\0';
    free(contenido);
    
    // Log obligatorio del enunciado
    log_info(logger, "## PID: %d - %s", pid, texto);
    free(texto);
}
