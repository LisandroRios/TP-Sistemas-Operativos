#include <utils/utils.h>
#include <kernel_memory.h>
#include <stdio.h>

static char** leer_instrucciones(char* path_completo, int* total) {
    FILE* archivo = fopen(path_completo, "r");
    if(archivo == NULL) {
        log_error(logger, "No se pudo abrir el archivo: %s", path_completo);
        *total = 0;
        return NULL;
    }

    int cantidad = 0;
    char linea[256]; 
    while(fgets(linea, sizeof(linea), archivo) != NULL) {
        cantidad++;
    }
    rewind(archivo);
    
    char** instrucciones = malloc(sizeof(char*) * cantidad);
    int i = 0;
    while(fgets(linea, sizeof(linea), archivo) != NULL) {
        int len = strlen(linea);
        if(len > 0 && linea[len-1] == '\n') {
            linea[len-1] = '\0';
        }
        instrucciones[i] = strdup(linea);
        i++;
    }

    fclose(archivo);
    *total = cantidad;
    return instrucciones;
}

// ── crear_proceso ─────────────────────────────────────────────────────────────
t_proceso* crear_proceso(uint32_t pid, char* script_path) {
    char path_completo[512];
    snprintf(path_completo, sizeof(path_completo), "%s/%s", scripts_basepath, script_path);

    int total = 0;
    char** instrucciones = leer_instrucciones(path_completo, &total);
    if(instrucciones == NULL) {
        log_error(logger, "PID: %d - No se pudieron leer las instrucciones de %s", pid, path_completo);
        return NULL;
    }

    t_proceso* proceso = malloc(sizeof(t_proceso));
    proceso->pid                 = pid;
    proceso->instrucciones       = instrucciones;
    proceso->total_instrucciones = total;
    memset(&proceso->registros, 0, sizeof(t_registros));
    
    // Inicializamos la tabla de segmentos vacía al crear el proceso
    proceso->tabla_segmentos = list_create();

    pthread_mutex_lock(&mutex_procesos);
    list_add(lista_procesos, proceso);
    pthread_mutex_unlock(&mutex_procesos);

    log_info(logger, "## PID: %d - Proceso Creado", pid);
    return proceso;
}

// ── buscar_proceso ────────────────────────────────────────────────────────────
t_proceso* buscar_proceso(uint32_t pid) {
    t_proceso* proceso_encontrado = NULL;

    pthread_mutex_lock(&mutex_procesos);
    for(int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso* proceso = list_get(lista_procesos, i);
        if(proceso->pid == pid) {
            proceso_encontrado = proceso;
            break; 
        }
    }
    pthread_mutex_unlock(&mutex_procesos); 

    if (proceso_encontrado == NULL) {
        log_error(logger, "PID: %d - Proceso no encontrado", pid);
    }
    return proceso_encontrado;
}

// ── finalizar_proceso ─────────────────────────────────────────────────────────
void finalizar_proceso(uint32_t pid) {
    pthread_mutex_lock(&mutex_procesos);
    
    t_proceso* proceso = NULL;
    for(int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso* p = list_get(lista_procesos, i);
        if(p->pid == pid) {
            proceso = list_remove(lista_procesos, i);
            break;
        }
    }
    
    pthread_mutex_unlock(&mutex_procesos);

    if(proceso == NULL) {
        log_error(logger, "finalizar_proceso: PID %d no encontrado", pid);
        return;
    }

    // 1. Liberamos la memoria RAM simulada (Segmentos)
    if (proceso->tabla_segmentos != NULL) {
        // Usamos un while para evitar desfasajes de índice al remover
        while (!list_is_empty(proceso->tabla_segmentos)) {
            t_segmento* seg = list_get(proceso->tabla_segmentos, 0);
            eliminar_segmento(proceso, seg->id);
        }
        list_destroy(proceso->tabla_segmentos);
    }

    // 2. Liberamos la memoria administrativa de C
    for(int i = 0; i < proceso->total_instrucciones; i++) {
        free(proceso->instrucciones[i]);
    }
    free(proceso->instrucciones);
    free(proceso);

    log_info(logger, "## PID: %d - Proceso finalizado y memoria liberada", pid);
}