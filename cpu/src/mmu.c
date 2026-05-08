#include "cpu.h"
#include "instrucciones.h"
#include <math.h>


t_segmento* buscar_segmento(t_list* tabla, uint32_t num_segmento);

uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion, t_contexto* contexto) {
    // División entera, no necesita floor() (que opera con doubles y puede perder precisión)------------+++++++++++
    uint32_t num_segmento = direccion_logica / tam_max_segmento;
    uint32_t desplazamiento = direccion_logica % tam_max_segmento;

    log_info(logger_cpu, "## MMU - Traduciendo direccion logica: %d -> Segmento: %d, Desplazamiento: %d", direccion_logica, num_segmento, desplazamiento);
    // busco el segmento en la tabla de segmentos del proceso, NECESITO q el contexto tenga la tabla de segmentos.
    t_segmento* segmento = buscar_segmento(contexto->tabla_segmentos, num_segmento);
    if (segmento == NULL) {
        log_error(logger_cpu, "## MMU - SEGMENTATION FAULT: el segmento %d no existe para el proceso %d", num_segmento, contexto->pid);
        devolver_al_kernel(contexto, SEG_FAULT, NULL);
        return (uint32_t)-1;
    }

    // Verifico que desplazamiento + tamaño de la operación no exceda el tamaño del segmento
    // (según enunciado: si desplazamiento + tamaño > tamaño del segmento → SEG_FAULT)
    if (desplazamiento + tamaño_operacion > segmento->tamaño){
        log_error(logger_cpu, "## MMU - SEGMENTATION FAULT: desplazamiento(%d) + tamaño(%d) > tamaño_segmento(%d) para proceso %d",
                  desplazamiento, tamaño_operacion, segmento->tamaño, contexto->pid);
        devolver_al_kernel(contexto, SEG_FAULT, NULL);
        return (uint32_t)-1;
    }
    //dir fisica = base del segmento + desplazamiento
    uint32_t direccion_fisica = segmento->base + desplazamiento;
    log_info(logger_cpu, "## MMU - Direccion logica %d traducida a fisica %d", direccion_logica, direccion_fisica);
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