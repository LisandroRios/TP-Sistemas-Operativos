#ifndef MMU_H_
#define MMU_H_

#include "cpu.h"

// Traduce una dirección lógica a física usando el esquema de segmentación del enunciado.
// Escribe true en *seg_fault_out si ocurre un SEGMENTATION FAULT (segmento inexistente
// o desplazamiento fuera de límites). En ese caso ya llama a devolver_al_kernel(SEG_FAULT).
// Retorna (uint32_t)-1 en caso de error.
uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion,
                            t_contexto* contexto, bool* seg_fault_out);

#endif