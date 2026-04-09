#include <utils/utils.h>

int main(int argc, char* argv[]) {
    
    logger = log_create("log.log", "ServidorScheduler", 1, LOG_LEVEL_DEBUG);
    int socketServerScheduler = iniciar_servidor(PUERTOSCHEDULER);
    log_info(logger, "Servidor listo para recibir al cliente");
    int clienteIO = esperar_cliente(socketServerScheduler);

	return 0;
}

