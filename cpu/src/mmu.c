#include "cpu.h"
#include "instrucciones.h"
#include <math.h>


t_segmento* buscar_segmento(t_list* tabla, uint32_t num_segmento);

uint32_t traducir_direccion(uint32_t direccion_logica, t_contexto* contexto) {
    uint32_t num_segmento = floor(direccion_logica / tam_max_segmento);
    uint32_t desplazamiento = direccion_logica % tam_max_segmento;

    log_info(logger_cpu, "## MMU - Traduciendo direccion logica: %d -> Segmento: %d, Desplazamiento: %d", direccion_logica, num_segmento, desplazamiento);
    // busco el segmento en la tabla de segmentos del proceso, NECESITO q el contexto tenga la tabla de segmentos.
    t_segmento* segmento = buscar_segmento(contexto->tabla_segmentos, num_segmento);
    if (segmento == NULL) {
        log_error(logger_cpu, "## MMU - SEGMENTATION FAULT: el segmento %d no existe para el proceso %d", num_segmento, contexto->pid);
        devolver_al_kernel(contexto, MEM_MEMORIA_CORRUPTA, NULL);
        return -1;
    }

    // verifico q el desplazamiento no exceda el tamaño del segmento
    if (desplazamiento >= segmento->tamaño){
        log_error(logger_cpu, "## MMU - SEGMENTATION FAULT: el desplazamiento %d excede el tamaño del segmento %d para el proceso %d", desplazamiento, num_segmento, contexto->pid);
        devolver_al_kernel(contexto, MEM_MEMORIA_CORRUPTA, NULL);
        return -1;
    }
    //dir fisica = base del segmento + desplazamiento
    uint32_t direccion_fisica = segmento->base + desplazamiento;
    log_info(logger_cpu, "## MMU - Direccion logica %d traducida", direccion_fisica);
    return direccion_fisica;
}

t_segmento* buscar_segmento(t_list* tabla, uint32_t num_segmento) {
    for (int i = 0; i < list_size(tabla); i++) {
        t_segmento* segmento = list_get(tabla, i);
        if (segmento->id == num_segmento) {
            return segmento;
        }
    }
    return NULL;
    //aca habia usado otra funcion que encontré en las commons, pero no me andaba :/ (_is_the_one)
}