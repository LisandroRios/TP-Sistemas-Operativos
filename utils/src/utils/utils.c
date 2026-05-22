#include <utils/utils.h>

t_log* logger;

void* atenderConexiones(void* arg) {
    //el pthread create solamente recibe void y devuelve void por eso lo reconvertis en int y lo desreferencias
    t_args_servidor* args = (t_args_servidor*)arg;
    
    while(1) {
        // esperar_cliente bloquea hasta que alguien se conecta
        int socket_cliente = esperar_cliente(args->socket_servidor);
        
		//Guardás el fd del cliente en el heap con malloc, no se puede pasar directamente el socket cliente porque es una variable local del while entonces con malloc todos los hilos tienen una copia independiente
        int* fd = malloc(sizeof(int));
        *fd = socket_cliente;
        
        // Por cada cliente que se conecta creás un hilo nuevo que corre handler_cliente. El pthread_detach le dice al sistema que cuando ese hilo termine se limpie solo
        pthread_t hilo;
        pthread_create(&hilo, NULL, args->handler , fd);
        
        // Detach: el hilo se limpia solo cuando termina
        pthread_detach(hilo);
    }
    return NULL;
}

void* serializar_paquete(t_paquete* paquete, int bytes)
{
	void * magic = malloc(bytes);
	int desplazamiento = 0;

	memcpy(magic + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(magic + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento+= sizeof(int);
	memcpy(magic + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento+= paquete->buffer->size;

	return magic;
}

int crear_conexion(char *ip, char* puerto)
{
	 struct addrinfo hints;
    struct addrinfo *server_info;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;

    // si getaddrinfo falla, retornamos -1 en lugar de explotar
    int resultado = getaddrinfo(ip, puerto, &hints, &server_info);
    if (resultado != 0) {
        printf("ERROR getaddrinfo: %s\n", gai_strerror(resultado));
        return -1;
    }

    int socket_cliente = socket(server_info->ai_family,
                                server_info->ai_socktype,
                                server_info->ai_protocol);

    if (socket_cliente < 0) {
        printf("ERROR creando socket\n");
        freeaddrinfo(server_info);
        return -1;
    }

    // connect falla si no hay nadie escuchando, pero no explota
    int conexion = connect(socket_cliente, server_info->ai_addr, server_info->ai_addrlen);
    if (conexion < 0) {
        printf("ERROR connect: no hay nadie escuchando en %s:%s\n", ip, puerto);
        freeaddrinfo(server_info);
        return -1;
    }

    freeaddrinfo(server_info);
    return socket_cliente;
}

/*void enviar_mensaje(char* mensaje, int socket_cliente)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2*sizeof(int);

	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}*/


void crear_buffer(t_paquete* paquete)
{
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = 0;
	paquete->buffer->stream = NULL;
}

t_paquete* crear_paquete(void)
{
	t_paquete* paquete = malloc(sizeof(t_paquete));
	paquete->codigo_operacion = 0;
	crear_buffer(paquete);
	return paquete;
}

void agregar_a_paquete(t_paquete* paquete, void* valor, int tamanio)
{
	paquete->buffer->stream = realloc(paquete->buffer->stream, paquete->buffer->size + tamanio + sizeof(int));

	memcpy(paquete->buffer->stream + paquete->buffer->size, &tamanio, sizeof(int));
	memcpy(paquete->buffer->stream + paquete->buffer->size + sizeof(int), valor, tamanio);

	paquete->buffer->size += tamanio + sizeof(int);
}

void enviar_paquete(t_paquete* paquete, int socket_cliente)
{
	int bytes = paquete->buffer->size + 2*sizeof(int);
	void* a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
}

void eliminar_paquete(t_paquete* paquete)
{
	free(paquete->buffer->stream);
	free(paquete->buffer);
	free(paquete);
}

void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}


int iniciar_servidor(char* puerto) {
    int socket_servidor;
    struct addrinfo hints, *servinfo;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;

    int resultado = getaddrinfo(NULL, puerto, &hints, &servinfo);
    if (resultado != 0) {
        printf("ERROR getaddrinfo: %s\n", gai_strerror(resultado));
        return -1;
    }

    socket_servidor = socket(servinfo->ai_family,
                             servinfo->ai_socktype,
                             servinfo->ai_protocol);
    if (socket_servidor < 0) {
        printf("ERROR creando socket servidor\n");
        freeaddrinfo(servinfo);
        return -1;
    }

    // esto evita el "Address already in use" cuando relanzás el proceso
    int reuseaddr = 1;
    setsockopt(socket_servidor, SOL_SOCKET, SO_REUSEADDR, &reuseaddr, sizeof(reuseaddr));

    if (bind(socket_servidor, servinfo->ai_addr, servinfo->ai_addrlen) < 0) {
        printf("ERROR en bind: puerto %s ya en uso?\n", puerto);
        freeaddrinfo(servinfo);
        return -1;
    }

    if (listen(socket_servidor, SOMAXCONN) < 0) {
        printf("ERROR en listen\n");
        freeaddrinfo(servinfo);
        return -1;
    }

    freeaddrinfo(servinfo);
    printf("Servidor escuchando en puerto %s\n", puerto);
    return socket_servidor;
}

int esperar_cliente(int socket_servidor){
    int socket_cliente = accept(socket_servidor, NULL, NULL);
    if (socket_cliente < 0) {
        log_error(logger, "Error en accept");
        return -1;
    }
   // log_info(logger, "Se conecto un cliente!");
    return socket_cliente;
}

int recibir_operacion(int socket_cliente){
	int cod_op;
	if(recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL) > 0)//de que conexion recibir, donde guardarlo, los bytes que espero recibir, esperar hasta tener esa cantidad de bytes
		return cod_op;
	else
	{
		close(socket_cliente);
		return -1;
	}
}

void enviar_string(int socket, char* string) {
    int largo = strlen(string) + 1;
    send(socket, &largo, sizeof(int), 0);
    send(socket, string, largo, 0);
}

char* recibir_string(int socket) {
    int largo;
    recv(socket, &largo, sizeof(int), MSG_WAITALL);
    char* string = malloc(largo);
    recv(socket, string, largo, MSG_WAITALL);
    return string;
}

void* recibir_buffer(int* size, int socket_cliente){
	void * buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}



void enviar_buffer(int socket, void* buffer, int tamanio) {
    send(socket, &tamanio, sizeof(int), 0);
    send(socket, buffer, tamanio, 0);
}



void enviar_operacion(int socket, t_op_code codigo) {
    send(socket, &codigo, sizeof(t_op_code), 0);
}



int realizarHandshake(int socket, t_op_code codigo, t_log* logger) {
    // Enviamos el código de operación como un uint32_t
    uint32_t op = (uint32_t)codigo;
    if (send(socket, &op, sizeof(uint32_t), 0) != sizeof(uint32_t)) {
        log_error(logger, "## Error al enviar handshake (op=%d)", codigo);
        return -1;
    }

    // Esperamos HANDSHAKE_OK
    uint32_t respuesta;
    if (recv(socket, &respuesta, sizeof(uint32_t), MSG_WAITALL) != sizeof(uint32_t)) {
        log_error(logger, "## Error al recibir respuesta de handshake");
        return -1;
    }

    if ((t_op_code)respuesta != HANDSHAKE_OK) {
        log_error(logger, "## Handshake rechazado (respuesta=%d)", respuesta);
        return -1;
    }

    log_info(logger, "## Handshake exitoso (op=%d)", codigo);
    return 0;
}




int recibirHandshake(int socket, t_log* logger) {
    uint32_t op;
    if (recv(socket, &op, sizeof(uint32_t), MSG_WAITALL) != sizeof(uint32_t)) {
        log_error(logger, "## Error al recibir handshake");
        return -1;
    }

    uint32_t respuesta = (uint32_t)HANDSHAKE_OK;
    if (send(socket, &respuesta, sizeof(uint32_t), 0) != sizeof(uint32_t)) {
        log_error(logger, "## Error al enviar HANDSHAKE_OK");
        return -1;
    }

    log_info(logger, "## Handshake recibido (op=%d)", op);
    return (int)op;
}