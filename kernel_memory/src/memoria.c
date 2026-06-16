#include "kernel_memory.h"

// Inicializa la lista de huecos vacía
void inicializar_estructuras_memoria() {
    lista_huecos_libres = list_create();
    memoria_total_sistema = 0;
}

// Cuando se conecta un MS, agrandamos la memoria global
void registrar_nuevo_memory_stick(int socket, char* ip, char* puerto, int tamaño) {
    t_info_memory_stick* ms = malloc(sizeof(t_info_memory_stick));
    ms->ip = strdup(ip);
    ms->puerto = strdup(puerto);
    ms->socket_fd = socket;
    ms->tamaño = tamaño;
    
    pthread_mutex_lock(&mutex_memoria);
    
    // Este memory stick arranca donde terminó el anterior
    ms->base_fisica = memoria_total_sistema; 
    memoria_total_sistema += tamaño;

    list_add(lista_memory_sticks, ms);

    // Agregamos el nuevo espacio disponible como un gran hueco al final
    t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
    nuevo_hueco->base = ms->base_fisica;
    nuevo_hueco->tamaño = tamaño;
    list_add(lista_huecos_libres, nuevo_hueco);
    
    pthread_mutex_unlock(&mutex_memoria);

    log_info(logger, "## Memory Stick registrado - Base: %d, Tamaño: %d. Memoria total: %d", 
             ms->base_fisica, tamaño, memoria_total_sistema);
}

// TODO: Implementar algoritmos de asignación
bool crear_segmento(t_proceso* proceso, int id_segmento, uint32_t tamaño) {
    // 1. Validación estricta del enunciado
    if (tamaño > (uint32_t)segment_max_size) {
        log_error(logger, "PID: %d - El tamaño %d supera el SEGMENT_MAX_SIZE (%d)", 
                  proceso->pid, tamaño, segment_max_size);
        return false;
    }

    pthread_mutex_lock(&mutex_memoria);

    t_hueco* hueco_elegido = NULL;
    int indice_elegido = -1;
    uint32_t total_libre = 0;

    // 2. Búsqueda dinámica según ALLOCATION_STRATEGY
    for (int i = 0; i < list_size(lista_huecos_libres); i++) {
        t_hueco* hueco = list_get(lista_huecos_libres, i);
        total_libre += hueco->tamaño;

        if (hueco->tamaño >= tamaño) {
            
            if (strcmp(allocation_strategy, "BEST") == 0) {
                if (hueco_elegido == NULL || hueco->tamaño < hueco_elegido->tamaño) {
                    hueco_elegido = hueco;
                    indice_elegido = i;
                }
            }
            else if (strcmp(allocation_strategy, "WORST") == 0) {
                if (hueco_elegido == NULL || hueco->tamaño > hueco_elegido->tamaño) {
                    hueco_elegido = hueco;
                    indice_elegido = i;
                }
            }
        }
    }

    // 3. Análisis de falla de asignación
    if (hueco_elegido == NULL) {
        pthread_mutex_unlock(&mutex_memoria);
        
        if (total_libre >= tamaño) {
            log_info(logger, "PID: %d - Fragmentación externa detectada. Iniciando compactación.", proceso->pid);
            compactar_memoria();
            // Intentar de nuevo después de compactar
            return crear_segmento(proceso, id_segmento, tamaño);
        } else {
            log_error(logger, "PID: %d - Out of Memory. El sistema no cuenta con espacio suficiente.", proceso->pid);
        }
        return false;
    }

    // 4. Asignación y creación del Segmento
    t_segmento* nuevo_segmento = malloc(sizeof(t_segmento));
    nuevo_segmento->id = id_segmento;
    nuevo_segmento->base = hueco_elegido->base;
    nuevo_segmento->tamaño = tamaño;

    if (proceso->tabla_segmentos == NULL) {
        proceso->tabla_segmentos = list_create();
    }
    list_add(proceso->tabla_segmentos, nuevo_segmento);

    // 5. Log Obligatorio
    log_info(logger, "## PID: %d - Segmento Creado %d - Tamaño: %d", 
             proceso->pid, id_segmento, tamaño);

    // 6. Actualización del Espacio Libre
    hueco_elegido->base += tamaño;
    hueco_elegido->tamaño -= tamaño;

    if (hueco_elegido->tamaño == 0) {
        list_remove(lista_huecos_libres, indice_elegido);
        free(hueco_elegido);
    }

    pthread_mutex_unlock(&mutex_memoria);
    return true;
}
    // 1. Validar que el tamaño no supere segment_max_size
    // 2. Elegir el hueco según allocation_strategy (FIRST, BEST, WORST)
    // 3. Si no hay hueco, pero la suma de todos los huecos alcanza -> Compactar
    // 4. Achicar el hueco elegido, crear el t_segmento y agregarlo a proceso->tabla_segmentos

static void consolidar_huecos() {
    // Ordenar por base
    for(int i = 0; i < list_size(lista_huecos_libres) - 1; i++) {
        for(int j = i + 1; j < list_size(lista_huecos_libres); j++) {
            t_hueco* a = list_get(lista_huecos_libres, i);
            t_hueco* b = list_get(lista_huecos_libres, j);
            if(a->base > b->base) {
                void* temp = list_get(lista_huecos_libres, i);
                list_replace(lista_huecos_libres, i, list_get(lista_huecos_libres, j));
                list_replace(lista_huecos_libres, j, temp);
            }
        }
    }

    // Fusionar contiguos
    int i = 0;
    while(i < list_size(lista_huecos_libres) - 1) {
        t_hueco* actual    = list_get(lista_huecos_libres, i);
        t_hueco* siguiente = list_get(lista_huecos_libres, i + 1);

        if(actual->base + actual->tamaño == siguiente->base) {
            actual->tamaño += siguiente->tamaño;
            list_remove(lista_huecos_libres, i + 1);
            free(siguiente);
        } else {
            i++;
        }
    }
}

void compactar_memoria() {
    // El mutex ya debe estar tomado por quien llama a esta función
    
    log_info(logger, "## Inicio de compactación");

    // Simular delay de compactación
    pthread_mutex_unlock(&mutex_memoria); // liberamos mientras dormimos
    usleep(compaction_delay * 1000);
    pthread_mutex_lock(&mutex_memoria);

    // Reorganizar todos los segmentos al principio de la memoria
    uint32_t base_actual = 0;

    for(int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso* proceso = list_get(lista_procesos, i);
        if(proceso->tabla_segmentos == NULL) continue;

        for(int j = 0; j < list_size(proceso->tabla_segmentos); j++) {
            t_segmento* seg = list_get(proceso->tabla_segmentos, j);
            seg->base = base_actual;
            base_actual += seg->tamaño;
        }
    }

    // Reconstruir los huecos: un solo hueco grande al final
    for(int i = 0; i < list_size(lista_huecos_libres); i++) {
        free(list_get(lista_huecos_libres, i));
    }
    list_clean(lista_huecos_libres);

    uint32_t espacio_libre = memoria_total_sistema - base_actual;
    if(espacio_libre > 0) {
        t_hueco* hueco_final = malloc(sizeof(t_hueco));
        hueco_final->base   = base_actual;
        hueco_final->tamaño = espacio_libre;
        list_add(lista_huecos_libres, hueco_final);
    }

    log_info(logger, "## Fin de compactación");
}

// eliminar segmentos
void eliminar_segmento(t_proceso* proceso, int id_segmento) {
    pthread_mutex_lock(&mutex_memoria);

    t_segmento* segmento_a_borrar = NULL;
    int index = -1;

    // 1. Buscar el segmento en la tabla del proceso
    for (int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
        t_segmento* seg = list_get(proceso->tabla_segmentos, i);
        if (seg->id == id_segmento) {
            segmento_a_borrar = seg;
            index = i;
            break;
        }
    }

    if (segmento_a_borrar != NULL) {
        // 2. Log obligatorio pedido por la cátedra
        log_info(logger, "## PID: %d - Segmento Eliminado %d - Tamaño: %d",
                 proceso->pid, id_segmento, segmento_a_borrar->tamaño);

        // 3. Devolver el espacio a la lista de huecos
        t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
        nuevo_hueco->base = segmento_a_borrar->base;
        nuevo_hueco->tamaño = segmento_a_borrar->tamaño;

        list_add(lista_huecos_libres, nuevo_hueco);
        
        // 4. Limpiar la estructura del proceso
        list_remove(proceso->tabla_segmentos, index);
        free(segmento_a_borrar);

        // 5. Consolidación de huecos libres
        consolidar_huecos();

    } else {
        log_error(logger, "Error: Segmento %d no encontrado en PID %d", id_segmento, proceso->pid);
    }

    pthread_mutex_unlock(&mutex_memoria);
}