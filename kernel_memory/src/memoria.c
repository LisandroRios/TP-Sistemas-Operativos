#include "kernel_memory.h"
#include <unistd.h>
#include <errno.h>

// Inicializa la lista de huecos vacía
void inicializar_estructuras_memoria() {
    lista_huecos_libres = list_create();
    memoria_total_sistema = 0;
}

// Serializa todo el acceso (lecturas y escrituras) al socket de notificaciones
// hacia el Scheduler: por ahí viajan tanto los avisos "fire and forget"
// (MEM_NUEVA_MEMORIA, MEM_FIN_COMPACTACION) como el pedido de compactación,
// que además espera una respuesta puntual del Scheduler.
static pthread_mutex_t mutex_notif_scheduler = PTHREAD_MUTEX_INITIALIZER;

// Evita lanzar dos compactaciones en simultáneo si varios MEM_ALLOC fallan
// por fragmentación mientras ya hay una en curso.
static pthread_mutex_t mutex_compactacion_flag = PTHREAD_MUTEX_INITIALIZER;
static bool compactacion_en_curso = false;

// Le avisa al Scheduler que hay memoria disponible para que intente
// des-suspender procesos (SUSP. READY -> READY). Se llama cada vez que
// aparece espacio nuevo: se libera un segmento, se conecta un Memory Stick,
// o termina una compactación. Si el Scheduler todavia no completo el
// handshake del canal de notificaciones, no hay a quien avisarle.
static void notificar_memoria_liberada() {
    pthread_mutex_lock(&mutex_notif_scheduler);
    if (socket_notif_scheduler != -1) {
        enviar_operacion(socket_notif_scheduler, MEM_NUEVA_MEMORIA);
    }
    pthread_mutex_unlock(&mutex_notif_scheduler);
}

static void notificar_fin_compactacion() {
    pthread_mutex_lock(&mutex_notif_scheduler);
    if (socket_notif_scheduler != -1) {
        enviar_operacion(socket_notif_scheduler, MEM_FIN_COMPACTACION);
    }
    pthread_mutex_unlock(&mutex_notif_scheduler);
}

bool ms_send_check(int socket_ms, const void* buf, size_t len) {
    return send(socket_ms, buf, len, MSG_NOSIGNAL) == (ssize_t)len;
}

bool ms_recv_check(int socket_ms, void* buf, size_t len) {
    return recv(socket_ms, buf, len, MSG_WAITALL) == (ssize_t)len;
}

// Un Memory Stick se desconectó a mitad de una operación: el proceso <pid>
// que la estaba pidiendo perdió esos datos (memoria corrupta / BSOD). Da de
// baja el stick de lista_memory_sticks -de forma idempotente, por si varios
// hilos lo detectan al mismo tiempo- para que cualquier acceso futuro a ese
// rango físico (de este u otro proceso) caiga directo en la rama de
// "dirección fuera de los límites" ya existente, y le avisa al Scheduler
// por el canal de notificaciones para que termine al proceso puntual.
void notificar_memoria_corrupta(uint32_t pid, int socket_ms) {
    pthread_mutex_lock(&mutex_memory_sticks);
    int indice = -1;
    t_info_memory_stick* ms_muerto = NULL;
    for (int i = 0; i < list_size(lista_memory_sticks); i++) {
        t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
        if (ms->socket_fd == socket_ms) {
            ms_muerto = ms;
            indice = i;
            break;
        }
    }
    if (ms_muerto != NULL) {
        list_remove(lista_memory_sticks, indice);
    }
    pthread_mutex_unlock(&mutex_memory_sticks);

    if (ms_muerto != NULL) {
        log_error(logger, "## Memory Stick caído (Base: %d, Tamaño: %d) - memoria corrupta",
                  ms_muerto->base_fisica, ms_muerto->tamaño);
        close(ms_muerto->socket_fd);
        free(ms_muerto->ip);
        free(ms_muerto->puerto);
        free(ms_muerto);
    }

    log_error(logger, "## PID: %d - Pantallazo azul: memoria corrupta", pid);

    pthread_mutex_lock(&mutex_notif_scheduler);
    if (socket_notif_scheduler != -1) {
        enviar_operacion(socket_notif_scheduler, MEM_MEMORIA_CORRUPTA);
        send(socket_notif_scheduler, &pid, sizeof(uint32_t), 0);
    }
    pthread_mutex_unlock(&mutex_notif_scheduler);
}

// Un Memory Stick puede desconectarse mientras está inactivo, sin que ningún
// proceso lo esté usando en ese momento (crear_segmento/suspender_proceso/etc
// solo se enteran de una caída si justo intentan hablarle a ESE stick). Sin
// nadie mirando la conexión mientras tanto, notificar_memoria_corrupta no se
// dispara nunca y el Scheduler jamás se entera del BSOD.
// Este hilo único recorre periódicamente todos los Memory Sticks conectados
// y espía (MSG_PEEK, sin consumir bytes reales del protocolo) si el socket
// sigue vivo. MSG_PEEK + MSG_DONTWAIT nunca bloquea: devuelve 0 si el peer
// cerró la conexión, -1/EAGAIN si sigue conectado y no mandó nada (caso
// normal, un Memory Stick nunca habla si no se le pide), o >0 si llegó algo
// inesperado (violación de protocolo, se ignora sin consumirlo).
#define INTERVALO_MONITOREO_MS 500
void* monitorear_memory_sticks(void* arg) {
    (void)arg;

    while (1) {
        usleep(INTERVALO_MONITOREO_MS * 1000);

        pthread_mutex_lock(&mutex_memory_sticks);
        int cantidad = list_size(lista_memory_sticks);
        int* sockets = malloc(sizeof(int) * (cantidad > 0 ? cantidad : 1));
        for (int i = 0; i < cantidad; i++) {
            t_info_memory_stick* ms = list_get(lista_memory_sticks, i);
            sockets[i] = ms->socket_fd;
        }
        pthread_mutex_unlock(&mutex_memory_sticks);

        for (int i = 0; i < cantidad; i++) {
            char byte_espia;
            ssize_t resultado = recv(sockets[i], &byte_espia, 1, MSG_PEEK | MSG_DONTWAIT);

            bool desconectado = (resultado == 0) ||
                (resultado < 0 && errno != EAGAIN && errno != EWOULDBLOCK);

            if (desconectado) {
                notificar_memoria_corrupta(PID_DESCONEXION_PASIVA, sockets[i]);
            }
        }

        free(sockets);
    }

    return NULL;
}

// Corre en un hilo aparte para no bloquear al CPU que disparó la fragmentación:
// ese CPU ya recibió su RESP_ERROR (ver crear_segmento) y sigue su ejecución
// con normalidad, así que puede ser desalojado como cualquier otro mientras
// esperamos acá la confirmación del Scheduler. Si esto se esperara en el mismo
// hilo que atiende el pedido de MEM_ALLOC, se generaría un deadlock: ese CPU
// nunca podría reportar su propio desalojo porque seguiría bloqueado esperando
// la respuesta a la syscall que todavía no le contestamos.
static void* hilo_solicitar_compactacion(void* arg) {
    (void)arg;

    pthread_mutex_lock(&mutex_notif_scheduler);
    bool ok = (socket_notif_scheduler != -1);
    if (ok) {
        enviar_operacion(socket_notif_scheduler, MEM_NOTIFICAR_COMPACTACION);

        t_op_code confirmacion;
        int n = recv(socket_notif_scheduler, &confirmacion, sizeof(t_op_code), MSG_WAITALL);
        ok = (n > 0 && confirmacion == RESP_OK);
    }
    pthread_mutex_unlock(&mutex_notif_scheduler);

    if (ok) {
        pthread_mutex_lock(&mutex_memoria);
        compactar_memoria(); // ya manda MEM_FIN_COMPACTACION y MEM_NUEVA_MEMORIA
        pthread_mutex_unlock(&mutex_memoria);
    } else {
        log_error(logger, "## No se pudo completar la compactación (Scheduler no confirmó el desalojo)");
    }

    pthread_mutex_lock(&mutex_compactacion_flag);
    compactacion_en_curso = false;
    pthread_mutex_unlock(&mutex_compactacion_flag);
    return NULL;
}

// Dispara la compactación en segundo plano si no hay una ya en curso.
static void solicitar_compactacion_si_hace_falta() {
    pthread_mutex_lock(&mutex_compactacion_flag);
    if (compactacion_en_curso) {
        pthread_mutex_unlock(&mutex_compactacion_flag);
        return; // ya hay una compactación en marcha, no hace falta pedir otra
    }
    compactacion_en_curso = true;
    pthread_mutex_unlock(&mutex_compactacion_flag);

    pthread_t hilo;
    pthread_create(&hilo, NULL, hilo_solicitar_compactacion, NULL);
    pthread_detach(hilo);
}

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

// Cuando se conecta un MS, agrandamos la memoria global
uint32_t registrar_nuevo_memory_stick(int socket, char* ip, char* puerto, int tamaño) {
    t_info_memory_stick* ms = malloc(sizeof(t_info_memory_stick));
    ms->ip = strdup(ip);
    ms->puerto = strdup(puerto);
    ms->socket_fd = socket;
    ms->tamaño = tamaño;

    pthread_mutex_lock(&mutex_memoria);

    // Este memory stick arranca donde terminó el anterior
    ms->base_fisica = memoria_total_sistema;
    memoria_total_sistema += tamaño;

    // Agregamos el nuevo espacio disponible como un gran hueco al final
    t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
    nuevo_hueco->base = ms->base_fisica;
    nuevo_hueco->tamaño = tamaño;
    list_add(lista_huecos_libres, nuevo_hueco);
    consolidar_huecos();

    pthread_mutex_unlock(&mutex_memoria);

    // lista_memory_sticks se protege con su propio mutex en todos los demás
    // puntos que la tocan (obtener_socket_ms, notificar_memoria_corrupta,
    // el listado a una CPU nueva en main.c) - mutex_memoria no alcanza.
    pthread_mutex_lock(&mutex_memory_sticks);
    list_add(lista_memory_sticks, ms);
    pthread_mutex_unlock(&mutex_memory_sticks);

    log_info(logger, "## Memory Stick registrado - Base: %d, Tamaño: %d. Memoria total: %d",
             ms->base_fisica, tamaño, memoria_total_sistema);

    notificar_memoria_liberada();

    return ms->base_fisica;
}

// TODO: Implementar algoritmos de asignación
t_resultado_alloc crear_segmento(t_proceso* proceso, int id_segmento, uint32_t tamaño) {
    // 1. Validación estricta del enunciado
    if (tamaño > (uint32_t)segment_max_size) {
        log_error(logger, "PID: %d - El tamaño %d supera el SEGMENT_MAX_SIZE (%d)",
                  proceso->pid, tamaño, segment_max_size);
        return ALLOC_ERROR;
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
            log_info(logger, "PID: %d - Fragmentación externa detectada. Se solicita compactación.", proceso->pid);
            // Disparamos la compactación en segundo plano. El llamador (KM
            // scheduler.c) traduce ALLOC_PENDIENTE en RESP_PENDIENTE, y el
            // Scheduler bloquea al proceso y reintenta este mismo pedido
            // cuando le llegue el aviso de que hay memoria nueva.
            solicitar_compactacion_si_hace_falta();
            return ALLOC_PENDIENTE;
        }

        // No entra ni sumando toda la memoria libre: compactar no sirve de
        // nada acá (no hay más espacio, solo está fragmentado el que hay).
        // Aun así no es un error definitivo: con mediano plazo de por medio,
        // otro proceso puede suspenderse o liberar un segmento en cualquier
        // momento y dejar hueco. Igual que la fragmentación, dejamos el
        // pedido pendiente: el Scheduler bloquea al proceso y lo reintenta
        // cuando llegue el próximo aviso de memoria liberada.
        log_info(logger, "PID: %d - Sin espacio suficiente por ahora. Se reintentará cuando se libere memoria.",
                 proceso->pid);
        return ALLOC_PENDIENTE;
    }

    // 4. Asignación y creación del Segmento
    t_segmento* nuevo_segmento = malloc(sizeof(t_segmento));
    nuevo_segmento->id = id_segmento;
    nuevo_segmento->base = hueco_elegido->base;
    nuevo_segmento->tamaño = tamaño;
    nuevo_segmento->enSwap = false;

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
    return ALLOC_OK;
}
    // 1. Validar que el tamaño no supere segment_max_size
    // 2. Elegir el hueco según allocation_strategy (FIRST, BEST, WORST)
    // 3. Si no hay hueco, pero la suma de todos los huecos alcanza -> Compactar
    // 4. Achicar el hueco elegido, crear el t_segmento y agregarlo a proceso->tabla_segmentos

// El archivo de SWAP arranca con un solo rango libre que cubre todos sus
// bloques. Se llama una vez que se conoce swap_block_size/swap_file_size
// (al conectarse el modulo SWAP).
void inicializar_swap_libre() {
    pthread_mutex_lock(&mutex_memoria);
    t_bloqueSwapLibre* rango = malloc(sizeof(t_bloqueSwapLibre));
    rango->bloqueInicio = 0;
    rango->cantidad = swap_file_size / swap_block_size;
    list_add(lista_bloques_swap_libres, rango);
    pthread_mutex_unlock(&mutex_memoria);
}

static void consolidar_bloques_swap() {
    for(int i = 0; i < list_size(lista_bloques_swap_libres) - 1; i++) {
        for(int j = i + 1; j < list_size(lista_bloques_swap_libres); j++) {
            t_bloqueSwapLibre* a = list_get(lista_bloques_swap_libres, i);
            t_bloqueSwapLibre* b = list_get(lista_bloques_swap_libres, j);
            if(a->bloqueInicio > b->bloqueInicio) {
                void* temp = list_get(lista_bloques_swap_libres, i);
                list_replace(lista_bloques_swap_libres, i, list_get(lista_bloques_swap_libres, j));
                list_replace(lista_bloques_swap_libres, j, temp);
            }
        }
    }

    int i = 0;
    while(i < list_size(lista_bloques_swap_libres) - 1) {
        t_bloqueSwapLibre* actual    = list_get(lista_bloques_swap_libres, i);
        t_bloqueSwapLibre* siguiente = list_get(lista_bloques_swap_libres, i + 1);

        if(actual->bloqueInicio + actual->cantidad == siguiente->bloqueInicio) {
            actual->cantidad += siguiente->cantidad;
            list_remove(lista_bloques_swap_libres, i + 1);
            free(siguiente);
        } else {
            i++;
        }
    }
}

// Reserva "bloques" bloques contiguos de SWAP (primer rango que alcance,
// first-fit: no hay estrategia BEST/WORST pedida para SWAP). El mutex ya
// debe estar tomado por el llamador. Devuelve false si no hay espacio.
static bool reservar_bloques_swap(int bloques, int* bloque_inicio_out) {
    for(int i = 0; i < list_size(lista_bloques_swap_libres); i++) {
        t_bloqueSwapLibre* rango = list_get(lista_bloques_swap_libres, i);
        if(rango->cantidad >= bloques) {
            *bloque_inicio_out = rango->bloqueInicio;
            rango->bloqueInicio += bloques;
            rango->cantidad -= bloques;
            if(rango->cantidad == 0) {
                list_remove(lista_bloques_swap_libres, i);
                free(rango);
            }
            return true;
        }
    }
    return false;
}

// Devuelve "bloques" bloques de SWAP al pool libre. El mutex ya debe estar
// tomado por el llamador.
static void liberar_bloques_swap(int bloque_inicio, int bloques) {
    t_bloqueSwapLibre* rango = malloc(sizeof(t_bloqueSwapLibre));
    rango->bloqueInicio = bloque_inicio;
    rango->cantidad = bloques;
    list_add(lista_bloques_swap_libres, rango);
    consolidar_bloques_swap();
}



// Segmento pendiente de reubicar durante una compactación: guarda los bytes
// leídos de su ubicación vieja (RAM local) hasta que se le asigne la nueva
// base y se puedan escribir en destino.
typedef struct {
    t_segmento* seg;
    void* datos; // NULL si no se pudo leer (sin MS para su base vieja, o MS caído)
    uint32_t pid; // dueño del segmento, para poder reportar memoria corrupta
} t_segmento_pendiente;

void compactar_memoria() {
    // El mutex ya debe estar tomado por quien llama a esta función

    log_info(logger, "## Inicio de compactación");

    // Simular delay de compactación
    pthread_mutex_unlock(&mutex_memoria); // liberamos mientras dormimos
    usleep(compaction_delay * 1000);
    pthread_mutex_lock(&mutex_memoria);

    // Primera pasada: leer los datos de CADA segmento desde su ubicación
    // actual, antes de reasignar ninguna base. El reempaquetado recorre los
    // procesos en un orden que no necesariamente coincide con el orden físico
    // actual de los segmentos en memoria, así que si se leyera y escribiera
    // segmento por segmento en el mismo paso, la escritura de uno podría
    // pisar la ubicación vieja (todavía no leída) de otro.
    t_list* pendientes = list_create();

    // lista_procesos se protege con mutex_procesos en procesos.c
    // (crear_proceso/finalizar_proceso) - hay que tomarlo acá también para
    // que un alta/baja de proceso concurrente con la compactación no mute la
    // lista mientras la estamos recorriendo.
    pthread_mutex_lock(&mutex_procesos);
    for(int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso* proceso = list_get(lista_procesos, i);
        if(proceso->tabla_segmentos == NULL) continue;

        for(int j = 0; j < list_size(proceso->tabla_segmentos); j++) {
            t_segmento* seg = list_get(proceso->tabla_segmentos, j);
            if(seg->enSwap) continue; // no está en RAM, no participa de la compactación

            uint32_t offset_viejo = 0;
            int socket_ms = obtener_socket_ms(seg->base, &offset_viejo);
            void* datos = NULL;

            if(socket_ms != -1) {
                datos = malloc(seg->tamaño);
                t_op_code op = MSTICK_LEER;
                bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
                       && ms_send_check(socket_ms, &offset_viejo, sizeof(uint32_t))
                       && ms_send_check(socket_ms, &seg->tamaño,  sizeof(uint32_t))
                       && ms_recv_check(socket_ms, datos, seg->tamaño);
                if(!ok) {
                    notificar_memoria_corrupta(proceso->pid, socket_ms);
                    free(datos);
                    datos = NULL;
                }
            } else {
                log_error(logger, "## No se encontró MS para leer el segmento %d del PID %d al compactar",
                          seg->id, proceso->pid);
            }

            t_segmento_pendiente* pendiente = malloc(sizeof(t_segmento_pendiente));
            pendiente->seg = seg;
            pendiente->datos = datos;
            pendiente->pid = proceso->pid;
            list_add(pendientes, pendiente);
        }
    }
    pthread_mutex_unlock(&mutex_procesos);

    // Segunda pasada: ya con todos los datos viejos a salvo en RAM, reasignar
    // las bases empaquetando desde el principio y escribir cada segmento en
    // su nueva ubicación (puede caer en un Memory Stick distinto al original).
    uint32_t base_actual = 0;

    for(int i = 0; i < list_size(pendientes); i++) {
        t_segmento_pendiente* pendiente = list_get(pendientes, i);
        t_segmento* seg = pendiente->seg;

        if(pendiente->datos != NULL) {
            uint32_t offset_nuevo = 0;
            int socket_ms = obtener_socket_ms(base_actual, &offset_nuevo);

            if(socket_ms != -1) {
                t_op_code op = MSTICK_ESCRIBIR;
                t_op_code resp_ms;
                bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
                       && ms_send_check(socket_ms, &offset_nuevo, sizeof(uint32_t))
                       && ms_send_check(socket_ms, &seg->tamaño,  sizeof(uint32_t))
                       && ms_send_check(socket_ms, pendiente->datos, seg->tamaño)
                       && ms_recv_check(socket_ms, &resp_ms, sizeof(t_op_code))
                       && resp_ms == RESP_OK;
                if(!ok) {
                    notificar_memoria_corrupta(pendiente->pid, socket_ms);
                }
            } else {
                log_error(logger, "## No se encontró MS para reubicar el segmento %d en la dirección %d al compactar",
                          seg->id, base_actual);
            }
            free(pendiente->datos);
        }

        seg->base = base_actual;
        base_actual += seg->tamaño;
        free(pendiente);
    }
    list_destroy(pendientes);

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

    // Primero el fin de compactación (así el Scheduler baja la bandera
    // `compactando`) y recién después el aviso de memoria nueva: si se
    // mandaran al revés, intentarDesuspenderProcesos() en el Scheduler
    // ignoraría el aviso porque todavía se cree que sigue compactando.
    notificar_fin_compactacion();
    notificar_memoria_liberada();
}

// eliminar segmentos
void eliminar_segmento(t_proceso* proceso, int id_segmento) {
    pthread_mutex_lock(&mutex_memoria);

    t_segmento* segmento_a_borrar = NULL;
    int index = -1;
    bool se_libero_espacio = false;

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

        // 3. Devolver el espacio: a RAM si estaba en memoria, a SWAP si estaba
        // suspendido (base significa cosas distintas en cada caso).
        if (segmento_a_borrar->enSwap) {
            int bloques = (segmento_a_borrar->tamaño + swap_block_size - 1) / swap_block_size;
            liberar_bloques_swap(segmento_a_borrar->base, bloques);
        } else {
            t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
            nuevo_hueco->base = segmento_a_borrar->base;
            nuevo_hueco->tamaño = segmento_a_borrar->tamaño;

            list_add(lista_huecos_libres, nuevo_hueco);
            consolidar_huecos();

            se_libero_espacio = true;
        }

        // 4. Limpiar la estructura del proceso
        list_remove(proceso->tabla_segmentos, index);
        free(segmento_a_borrar);

    } else {
        log_error(logger, "Error: Segmento %d no encontrado en PID %d", id_segmento, proceso->pid);
    }

    pthread_mutex_unlock(&mutex_memoria);

    if (se_libero_espacio) {
        notificar_memoria_liberada();
    }
}

// Suspender un proceso: mover todos sus segmentos a SWAP
void suspender_proceso(t_proceso* proceso) {
    pthread_mutex_lock(&mutex_memoria);

    for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
        t_segmento* seg = list_get(proceso->tabla_segmentos, i);
        if(seg->enSwap) continue; // ya estaba suspendido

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
        void* datos = malloc(seg->tamaño);
        t_op_code op = MSTICK_LEER;
        bool ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
               && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
               && ms_send_check(socket_ms, &seg->tamaño,    sizeof(uint32_t))
               && ms_recv_check(socket_ms, datos, seg->tamaño);
        if(!ok) {
            notificar_memoria_corrupta(proceso->pid, socket_ms);
            free(datos);
            continue;
        }

        // Reservar bloques contiguos de SWAP para este segmento
        int bloque_base;
        if(!reservar_bloques_swap(bloques, &bloque_base)) {
            log_error(logger, "## PID: %d - No hay espacio en SWAP para suspender segmento %d",
                      proceso->pid, seg->id);
            free(datos);
            continue;
        }

        // Escribir en SWAP bloque por bloque, validando cada respuesta
        int bytes_restantes = seg->tamaño;
        int offset_datos = 0;
        bool swap_ok = true;

        for(int b = 0; b < bloques && swap_ok; b++) {
            int num_bloque = bloque_base + b;

            // Buffer de un bloque inicializado en 0
            void* buffer_bloque = calloc(swap_block_size, 1);

            // Copiar los bytes que corresponden a este bloque
            int bytes_a_copiar = bytes_restantes < swap_block_size ?
                                 bytes_restantes : swap_block_size;
            memcpy(buffer_bloque, datos + offset_datos, bytes_a_copiar);

            t_op_code op_swap = SWAP_ESCRIBIR_BLOQUE;
            t_op_code resp_swap;
            swap_ok = ms_send_check(socket_swap, &op_swap, sizeof(t_op_code))
                   && ms_send_check(socket_swap, &num_bloque, sizeof(int))
                   && ms_send_check(socket_swap, buffer_bloque, swap_block_size)
                   && ms_recv_check(socket_swap, &resp_swap, sizeof(t_op_code))
                   && resp_swap == RESP_OK;

            if(swap_ok) {
                log_info(logger, "## Escritura del bloque: %d", num_bloque);
            }

            free(buffer_bloque);
            offset_datos    += bytes_a_copiar;
            bytes_restantes -= bytes_a_copiar;
        }

        free(datos);

        if(!swap_ok) {
            // El SWAP se desconectó a mitad de la escritura: devolvemos los
            // bloques reservados y dejamos el segmento tal cual estaba en RAM
            // (no se liberó ningún hueco todavía, así que no hay nada que
            // deshacer de ese lado).
            liberar_bloques_swap(bloque_base, bloques);
            notificar_memoria_corrupta(proceso->pid, socket_swap);
            continue;
        }

        // Liberar el espacio en memoria principal
        t_hueco* nuevo_hueco = malloc(sizeof(t_hueco));
        nuevo_hueco->base   = seg->base;
        nuevo_hueco->tamaño = seg->tamaño;
        list_add(lista_huecos_libres, nuevo_hueco);
        consolidar_huecos();

        // Guardar en el segmento en qué bloque de SWAP está
        seg->base = bloque_base;
        seg->enSwap = true;
    }

    pthread_mutex_unlock(&mutex_memoria);
    log_info(logger, "## PID: %d - Proceso suspendido", proceso->pid);
}

// Des-suspender un proceso: traer todos sus segmentos de SWAP a memoria principal
void dessuspender_proceso(t_proceso* proceso) {
    pthread_mutex_lock(&mutex_memoria);

    for(int i = 0; i < list_size(proceso->tabla_segmentos); i++) {
        t_segmento* seg = list_get(proceso->tabla_segmentos, i);
        if(!seg->enSwap) continue; // ya estaba en RAM

        int bloques = (seg->tamaño + swap_block_size - 1) / swap_block_size;
        int bloque_base = seg->base; // recuperamos el bloque base guardado

        // Leer los datos del SWAP bloque por bloque, validando cada respuesta
        void* datos = malloc(seg->tamaño);
        int offset_datos = 0;
        int bytes_restantes = seg->tamaño;
        bool swap_ok = true;

        for(int b = 0; b < bloques && swap_ok; b++) {
            int num_bloque = bloque_base + b;
            void* buffer_bloque = malloc(swap_block_size);

            t_op_code op_swap = SWAP_LEER_BLOQUE;
            swap_ok = ms_send_check(socket_swap, &op_swap, sizeof(t_op_code))
                   && ms_send_check(socket_swap, &num_bloque, sizeof(int))
                   && ms_recv_check(socket_swap, buffer_bloque, swap_block_size);

            if(swap_ok) {
                log_info(logger, "## Lectura del bloque: %d", num_bloque);
                int bytes_a_copiar = bytes_restantes < swap_block_size ?
                                     bytes_restantes : swap_block_size;
                memcpy(datos + offset_datos, buffer_bloque, bytes_a_copiar);
                offset_datos    += bytes_a_copiar;
                bytes_restantes -= bytes_a_copiar;
            }

            free(buffer_bloque);
        }

        if(!swap_ok) {
            // El SWAP se desconectó a mitad de la lectura: el proceso pierde
            // este segmento. Dejamos el resto de la tabla tal cual (los
            // segmentos que ya estaban en RAM siguen ahí, los que faltan
            // des-suspender siguen marcados enSwap=true).
            notificar_memoria_corrupta(proceso->pid, socket_swap);
            free(datos);
            pthread_mutex_unlock(&mutex_memoria);
            return;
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

        t_op_code op = MSTICK_ESCRIBIR;
        t_op_code resp_ms;
        bool escritura_ok = ms_send_check(socket_ms, &op, sizeof(t_op_code))
               && ms_send_check(socket_ms, &offset_interno, sizeof(uint32_t))
               && ms_send_check(socket_ms, &seg->tamaño,    sizeof(uint32_t))
               && ms_send_check(socket_ms, datos,           seg->tamaño)
               && ms_recv_check(socket_ms, &resp_ms, sizeof(t_op_code))
               && resp_ms == RESP_OK;
        if(!escritura_ok) {
            notificar_memoria_corrupta(proceso->pid, socket_ms);
            free(datos);
            pthread_mutex_unlock(&mutex_memoria);
            return;
        }

        // Actualizar el hueco
        hueco_elegido->base   += seg->tamaño;
        hueco_elegido->tamaño -= seg->tamaño;
        if(hueco_elegido->tamaño == 0) {
            list_remove(lista_huecos_libres, indice_elegido);
            free(hueco_elegido);
        }

        // El segmento ya está de vuelta en RAM: devolvemos sus bloques de SWAP
        liberar_bloques_swap(bloque_base, bloques);
        seg->enSwap = false;

        free(datos);
    }

    pthread_mutex_unlock(&mutex_memoria);
    log_info(logger, "## PID: %d - Proceso des-suspendido", proceso->pid);
}

// Lee <tamanio> bytes desde <desplazamiento> dentro de un segmento que está
// en SWAP (seg->enSwap == true). seg->base guarda ahí el bloque de SWAP
// donde arranca el segmento (ver suspender_proceso), así que hay que ir a
// buscar los bytes a SWAP en vez de a un Memory Stick. Un segmento puede
// ocupar varios bloques; si el rango pedido no empieza alineado al bloque,
// se lee igual el bloque completo y se recorta la parte que corresponde.
bool leer_segmento_swap(t_proceso* proceso, t_segmento* seg, uint32_t desplazamiento,
                         uint32_t tamanio, void* out) {
    int primerBloque   = desplazamiento / swap_block_size;
    int offsetEnBloque = desplazamiento % swap_block_size;
    int bloques = (offsetEnBloque + tamanio + swap_block_size - 1) / swap_block_size;

    int offsetOut  = 0;
    int restantes  = tamanio;

    for (int b = 0; b < bloques; b++) {
        int numBloque = seg->base + primerBloque + b;
        void* bufferBloque = malloc(swap_block_size);

        t_op_code op_swap = SWAP_LEER_BLOQUE;
        bool ok = ms_send_check(socket_swap, &op_swap, sizeof(t_op_code))
               && ms_send_check(socket_swap, &numBloque, sizeof(int))
               && ms_recv_check(socket_swap, bufferBloque, swap_block_size);

        if (!ok) {
            free(bufferBloque);
            notificar_memoria_corrupta(proceso->pid, socket_swap);
            return false;
        }

        int inicioEnBloque   = (b == 0) ? offsetEnBloque : 0;
        int bytesDeEsteBloque = swap_block_size - inicioEnBloque;
        if (bytesDeEsteBloque > restantes) bytesDeEsteBloque = restantes;

        memcpy((char*)out + offsetOut, (char*)bufferBloque + inicioEnBloque, bytesDeEsteBloque);
        offsetOut += bytesDeEsteBloque;
        restantes -= bytesDeEsteBloque;

        free(bufferBloque);
    }
    return true;
}

// Escribe <tamanio> bytes en <desplazamiento> dentro de un segmento que está
// en SWAP. Como SWAP solo expone lectura/escritura de bloques completos, si
// el rango a escribir no cubre un bloque entero hace falta un read-modify-
// write para no pisar el resto del contenido de ese bloque.
bool escribir_segmento_swap(t_proceso* proceso, t_segmento* seg, uint32_t desplazamiento,
                             uint32_t tamanio, void* datos) {
    int primerBloque   = desplazamiento / swap_block_size;
    int offsetEnBloque = desplazamiento % swap_block_size;
    int bloques = (offsetEnBloque + tamanio + swap_block_size - 1) / swap_block_size;

    int offsetDatos = 0;
    int restantes    = tamanio;

    for (int b = 0; b < bloques; b++) {
        int numBloque = seg->base + primerBloque + b;
        void* bufferBloque = malloc(swap_block_size);

        t_op_code op_leer = SWAP_LEER_BLOQUE;
        bool ok = ms_send_check(socket_swap, &op_leer, sizeof(t_op_code))
               && ms_send_check(socket_swap, &numBloque, sizeof(int))
               && ms_recv_check(socket_swap, bufferBloque, swap_block_size);

        if (!ok) {
            free(bufferBloque);
            notificar_memoria_corrupta(proceso->pid, socket_swap);
            return false;
        }

        int inicioEnBloque    = (b == 0) ? offsetEnBloque : 0;
        int bytesDeEsteBloque = swap_block_size - inicioEnBloque;
        if (bytesDeEsteBloque > restantes) bytesDeEsteBloque = restantes;

        memcpy((char*)bufferBloque + inicioEnBloque, (char*)datos + offsetDatos, bytesDeEsteBloque);

        t_op_code op_escribir = SWAP_ESCRIBIR_BLOQUE;
        t_op_code resp;
        ok = ms_send_check(socket_swap, &op_escribir, sizeof(t_op_code))
          && ms_send_check(socket_swap, &numBloque, sizeof(int))
          && ms_send_check(socket_swap, bufferBloque, swap_block_size)
          && ms_recv_check(socket_swap, &resp, sizeof(t_op_code))
          && resp == RESP_OK;

        free(bufferBloque);

        if (!ok) {
            notificar_memoria_corrupta(proceso->pid, socket_swap);
            return false;
        }

        offsetDatos += bytesDeEsteBloque;
        restantes   -= bytesDeEsteBloque;
    }
    return true;
}