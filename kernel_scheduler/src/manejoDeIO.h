#ifndef MODULO_IO_H_
#define MODULO_IO_H_

#include "main.h"

void* manejarConexionIO(int socketCliente);
void manejarFinIO(int socketIO);
t_modulo_io* buscarModuloPorSocket(int socketIO);
t_modulo_io* buscarModulo(t_op_code tipo);

#endif