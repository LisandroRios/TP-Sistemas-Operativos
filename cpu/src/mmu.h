#ifndef MMU_H_
#define MMU_H_

#include "cpu.h"

uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion, t_contexto* contexto);
t_segmento* buscar_segmento(t_list* tabla, uint32_t num_segmento);

#endif