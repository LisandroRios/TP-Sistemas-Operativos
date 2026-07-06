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
            log_info(logger, "PID: %d - Fragmentación externa detectada. Se requiere compactación.", proceso->pid);
            // Retornamos false, pero no lanzamos Out of Memory.
            // El Scheduler es quien debe iniciar la compactación.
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

// Suspender un proceso: mover todos sus segmentos a SWAP
void suspender_proceso(t_proceso* proceso) {
    pthread_mutex_lock(&mutex_memoria);

    // Necesitamos saber cuántos bloques ocupa cada segmento
    // bloques_necesarios = ceil(tamaño_segmento / block_size)
    
    for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
        t_segmento* seg = list_get(proceso->tabla_segmentos, i);

        // Calcular cuántos bloques necesita este segmento
        int bloques = (seg->tamaño + swap_block_size - 1) / swap_block_size;

        // Leer el segmento del Memory Stick
        uint32_t offset_interno = 0;
        int socket_ms = obtener_socket_ms(seg->base, &offset_interno);

        if(socket_ms == -1) {
            log_error(logger, "## PID: %d - No se encontró MS para suspender segmento %d", 
                      proceso->pid, seg->id);
            continue;
        }

        // Leer los datos del MS
        enviar_operacion(socket_ms, MSTICK_LEER);
        send(socket_ms, &offset_interno,  sizeof(uint32_t), 0);
        send(socket_ms, &seg->tamaño,     sizeof(uint32_t), 0);

        void* datos = malloc(seg->tamaño);
        recv(socket_ms, datos, seg->tamaño, MSG_WAITALL);

        // Escribir en SWAP bloque por bloque
        int bloque_base = seg->id * bloques; // bloque inicial en SWAP
        int bytes_restantes = seg->tamaño;
        int offset_datos = 0;

        for(int b = 0; b < bloques; b++) {
            int num_bloque = bloque_base + b;
            
            // Buffer de un bloque inicializado en 0
            void* buffer_bloque = calloc(swap_block_size, 1);
            
            // Copiar los bytes que corresponden a este bloque
            int bytes_a_copiar = bytes_restantes < swap_block_size ? 
                                 bytes_restantes : swap_block_size;
            memcpy(buffer_bloque, datos + offset_datos, bytes_a_copiar);

            // Mandar al SWAP
            enviar_operacion(socket_swap, SWAP_ESCRIBIR_BLOQUE);
            send(socket_swap, &num_bloque,    sizeof(int), 0);
            send(socket_swap, buffer_bloque,  swap_block_size, 0);

            // Esperar confirmación
            t_op_code ok;
            recv(socket_swap, &ok, sizeof(t_op_code), MSG_WAITALL);

            log_info(logger, "## Escritura del bloque: %d", num_bloque);

            free(buffer_bloque);
            offset_datos    += bytes_a_copiar;
            bytes_restantes -= bytes_a_copiar;
        }

        free(datos);

        // Liberar el espacio en memoria principal
        t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
        nuevo_hueco->base   = seg->base;
        nuevo_hueco->tamaño = seg->tamaño;
        list_add(lista_huecos_libres, nuevo_hueco);
        consolidar_huecos();

        // Guardar en el segmento en qué bloque de SWAP está
        seg->base = bloque_base; // reutilizamos base para guardar el bloque base en SWAP
    }

    pthread_mutex_unlock(&mutex_memoria);
    log_info(logger, "## PID: %d - Proceso suspendido", proceso->pid);
}

// Des-suspender un proceso: traer todos sus segmentos de SWAP a memoria principal
void dessuspender_proceso(t_proceso* proceso) {
    pthread_mutex_lock(&mutex_memoria);

    for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
        t_segmento* seg = list_get(proceso->tabla_segmentos, i);

        int bloques = (seg->tamaño + swap_block_size - 1) / swap_block_size;
        int bloque_base = seg->base; // recuperamos el bloque base guardado

        // Leer los datos del SWAP bloque por bloque
        void* datos = malloc(seg->tamaño);
        int offset_datos = 0;
        int bytes_restantes = seg->tamaño;

        for(int b = 0; b < bloques; b++) {
            int num_bloque = bloque_base + b;

            enviar_operacion(socket_swap, SWAP_LEER_BLOQUE);
            send(socket_swap, &num_bloque, sizeof(int), 0);

            void* buffer_bloque = malloc(swap_block_size);
            recv(socket_swap, buffer_bloque, swap_block_size, MSG_WAITALL);

            log_info(logger, "## Lectura del bloque: %d", num_bloque);

            int bytes_a_copiar = bytes_restantes < swap_block_size ?
                                 bytes_restantes : swap_block_size;
            memcpy(datos + offset_datos, buffer_bloque, bytes_a_copiar);

            free(buffer_bloque);
            offset_datos    += bytes_a_copiar;
            bytes_restantes -= bytes_a_copiar;
        }

        // Buscar un hueco en memoria principal para el segmento
        t_hueco* hueco_elegido = NULL;
        int indice_elegido = -1;

        for(int j = 0; j < list_size(lista_huecos_libres); j++) {
            t_hueco* h = list_get(lista_huecos_libres, j);
            if(h->tamaño >= seg->tamaño) {
                if(strcmp(allocation_strategy, "BEST") == 0) {
                    if(hueco_elegido == NULL || h->tamaño < hueco_elegido->tamaño) {
                        hueco_elegido  = h;
                        indice_elegido = j;
                    }
                } else {
                    if(hueco_elegido == NULL || h->tamaño > hueco_elegido->tamaño) {
                        hueco_elegido  = h;
                        indice_elegido = j;
                    }
                }
            }
        }

        if(hueco_elegido == NULL) {
            log_error(logger, "## PID: %d - No hay espacio para des-suspender", proceso->pid);
            free(datos);
            pthread_mutex_unlock(&mutex_memoria);
            return;
        }

        // Restaurar la base física del segmento
        seg->base = hueco_elegido->base;

        // Escribir los datos en el MS
        uint32_t offset_interno = 0;
        int socket_ms = obtener_socket_ms(seg->base, &offset_interno);

        enviar_operacion(socket_ms, MSTICK_ESCRIBIR);
        send(socket_ms, &offset_interno, sizeof(uint32_t), 0);
        send(socket_ms, &seg->tamaño,    sizeof(uint32_t), 0);
        send(socket_ms, datos,           seg->tamaño,      0);

        t_op_code ok;
        recv(socket_ms, &ok, sizeof(t_op_code), MSG_WAITALL);

        // Actualizar el hueco
        hueco_elegido->base   += seg->tamaño;
        hueco_elegido->tamaño -= seg->tamaño;
        if(hueco_elegido->tamaño == 0) {
            list_remove(lista_huecos_libres, indice_elegido);
            free(hueco_elegido);
        }

        free(datos);
    }

    pthread_mutex_unlock(&mutex_memoria);
    log_info(logger, "## PID: %d - Proceso des-suspendido", proceso->pid);
}