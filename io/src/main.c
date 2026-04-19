#include <utils/utils.h>

int main(int argc, char* argv[]) {
    // argv[1] = path al config
    // argv[2] = tipo de IO (STDIN, STDOUT, SLEEP)

    // 1. Logger 
    logger = log_create("io.log", argv[2], 1, LOG_LEVEL_DEBUG);

    // 2. Leer config
    t_config* config = config_create(argv[1]);
    char* ip_scheduler     = config_get_string_value(config, "IP_KERNEL_SCHEDULER");
    char* puerto_scheduler = config_get_string_value(config, "PUERTO_KERNEL_SCHEDULER");

    // 3. Conectarse al Scheduler
    int socketScheduler = crear_conexion(ip_scheduler, puerto_scheduler);
    if(socketScheduler < 0) {
        log_error(logger, "No se pudo conectar al Scheduler");
        return -1;
    }
    log_info(logger, "Conectado al Scheduler");

    // 4. Mandar el handshake
    // Le avisa al Scheduler "soy un módulo IO"
    int operacion = HANDSHAKE_IO;
    send(socketScheduler, &operacion, sizeof(int), 0);
    log_info(logger, "Handshake enviado al Scheduler");

    // 5. Quedarse esperando órdenes del Scheduler
    while(1) {
        int orden = recibir_operacion(socketScheduler);
        if(orden < 0) {
            log_error(logger, "Se perdio la conexion con el Scheduler");
            break;
        }
        log_info(logger, "Recibi una orden del Scheduler: %d", orden);
    }


    liberar_conexion(socketScheduler);
    config_destroy(config);
    return 0;
}