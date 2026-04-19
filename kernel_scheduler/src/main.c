#include <utils/utils.h>
#include <main.h>

int main(int argc, char* argv[]) {
    
    logger = log_create("log.log", "ServidorScheduler", 1, LOG_LEVEL_DEBUG);

    t_config* config = config_create(argv[1]);

    char* puertoEscucha              = config_get_string_value(config, "PUERTO_ESCUCHA");
    char* ipKernelMemory             = config_get_string_value(config, "IP_KERNEL_MEMORY");
    char* puertoKernelMemory         = config_get_string_value(config, "PUERTO_KERNEL_MEMORY");


//conectar con la memoria kernel
    int socketKernelMemory = crear_conexion(ipKernelMemory, puertoKernelMemory);
    if(socketKernelMemory < 0) {
        log_error(logger, "No se pudo conectar a Kernel Memory");
        return -1;
    }
    log_info(logger, "Conectado a Kernel Memory");

//Mandamos el HANDSHAKE

    t_op_code handshake = HANDSHAKE_KERNEL_SCHEDULER;
    send(socketKernelMemory, &handshake, sizeof(t_op_code), 0);

// levantar el servidor para que conecte CPUs e IO
    int socketServidor = iniciar_servidor(puertoEscucha);
    if(socketServidor < 0) {
        log_error(logger, "No se pudo iniciar el servidor");
        return -1;
    }
    log_info(logger, "Servidor listo para recibir conexiones");
    
    //Loop de accept en un hilo separado(se los explico como funciona)

    t_args_servidor* args = malloc(sizeof(t_args_servidor));
    args->socket_servidor = socketServidor;
    args->handler = handler_cliente;


    pthread_t hilo_servidor; //declara un hilo 
    pthread_create(&hilo_servidor, NULL, atender_conexiones, args);// crea un hilo, le pasamos el hilo que declaramos arriba, los atributos del hilo NULL los deja en default, la funcion que va a realizar el hilo que no va  aterminar hasta q no llegue a su fin, el argumento que le pasas a la abterior funcion.S
    
    // El main se queda esperando a que el hilo termine (que nunca termina)
    pthread_join(hilo_servidor, NULL);//esto le dice al main que espere hasta que el hilo termine para seguir pero como la funcion que esta haciendo es atender conexiones(ver en el utils) tiene un while nunca va a cortar entonces siempre se va a quedar esperanco un llamado

    config_destroy(config);
    return 0;
}


void* handler_cliente(void* arg) {

    // Recuperamos el fd y liberamos el malloc de atender_conexiones
    int socket_cliente = *(int*)arg;
    free(arg);
    
    // Recibimos el primer mensaje para saber quién es
    int operacion = recibir_operacion(socket_cliente);
    
    switch(operacion) {
        case HANDSHAKE_CPU:
            log_info(logger, "Se conecto una CPU");
            break;
        case HANDSHAKE_IO:
            log_info(logger, "Se conecto un modulo IO");
            break;
        default:
            log_warning(logger, "Conexion desconocida, cerrando");
            close(socket_cliente);
    }
    return NULL;
}
