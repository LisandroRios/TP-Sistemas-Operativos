#include "cpu.h"
#include "instrucciones.h"


// buscar_segmento: función interna, no expuesta en el header.
// Recorre la tabla buscando el segmento con el id indicado.
static t_segmento* buscar_segmento(t_list* tabla, uint32_t num_segmento) {
    for (int i = 0; i < list_size(tabla); i++) {
        t_segmento* segmento = list_get(tabla, i);
        if ((uint32_t)segmento->id == num_segmento) {
            return segmento;
        }
    }
    return NULL;
}

// traducir_direccion: convierte una dirección lógica a física usando el esquema de segmentación.
// Fórmula del enunciado:
//   num_segmento   = floor(dir_logica / tam_max_segmento)  [division entera exacta, no necesita math.h]
//   desplazamiento = dir_logica % tam_max_segmento
//
// Si la traducción falla (segmento no existe o desbordamiento), escribe true en *seg_fault_out,
// llama a devolver_al_kernel() con SEG_FAULT y retorna (uint32_t)-1.
// El llamador debe verificar el valor de retorno Y de seg_fault_out antes de continuar.
uint32_t traducir_direccion(uint32_t direccion_logica, uint32_t tamaño_operacion,
                            t_contexto* contexto, bool* seg_fault_out) {
    *seg_fault_out = false;

    uint32_t num_segmento  = direccion_logica / (uint32_t)tam_max_segmento;
    uint32_t desplazamiento = direccion_logica % (uint32_t)tam_max_segmento;

    log_info(logger_cpu,
             "## MMU - Traduciendo dir. lógica: %d -> Segmento: %d, Desplazamiento: %d",
             direccion_logica, num_segmento, desplazamiento);

    // Buscar el segmento en la tabla del proceso
    t_segmento* segmento = buscar_segmento(contexto->tabla_segmentos, num_segmento);
    if (segmento == NULL) {
        log_error(logger_cpu,
                  "## MMU - SEGMENTATION FAULT: segmento %d no existe para PID %d",
                  num_segmento, contexto->pid);
        devolver_al_kernel(contexto, SEG_FAULT, NULL);
        *seg_fault_out = true;
        return (uint32_t)-1;
    }

    // Verificar que desplazamiento + tamaño no exceda el límite del segmento
    if (desplazamiento + tamaño_operacion > segmento->tamaño) {
        log_error(logger_cpu,
                  "## MMU - SEGMENTATION FAULT: desplazamiento(%d) + tamaño(%d) > tamaño_segmento(%d) para PID %d",
                  desplazamiento, tamaño_operacion, segmento->tamaño, contexto->pid);
        devolver_al_kernel(contexto, SEG_FAULT, NULL);
        *seg_fault_out = true;
        return (uint32_t)-1;
    }
    //dir fisica = base del segmento + desplazamiento
    uint32_t direccion_fisica = segmento->base + desplazamiento;
    log_info(logger_cpu,
             "## MMU - Dir. lógica %d -> Dir. física %d",
             direccion_logica, direccion_fisica);
    return direccion_fisica;
}