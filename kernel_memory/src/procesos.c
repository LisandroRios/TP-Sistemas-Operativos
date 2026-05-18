#include <utils/utils.h>
#include <kernel_memory.h>
#include <stdio.h>

static char** leer_instrucciones(char* path_completo, int* total) {
         // Abrir el archivo
    FILE* archivo = fopen(path_completo, "r");
    if(archivo == NULL) {
        log_error(logger, "No se pudo abrir el archivo: %s", path_completo);
        *total = 0;
        return NULL;
    }

    //contamos la cantidad de lineas del archivo
    int cantidad = 0;
        char linea[256]; // buffer temporal para leer cada línea
        while(fgets(linea, sizeof(linea), archivo) != NULL) {
        cantidad++;
        }
    // Volvemos al principio del archivo
    rewind(archivo);
    // Reservamos el array de strings
    char** instrucciones = malloc(sizeof(char*) * cantidad);
    // Leemos cada línea y la guardamos
    int i = 0;
    while(fgets(linea, sizeof(linea), archivo) != NULL) {

        // Sacar el \n del final si existe
        int len = strlen(linea);
        if(len > 0 && linea[len-1] == '\n') {
            linea[len-1] = '\0';
        }

        // Guardar una copia de la línea en el array de instrucciones
        instrucciones[i] = strdup(linea);
        i++;
    }

    fclose(archivo);
    *total = cantidad;
    return instrucciones;
}

// ── crear_proceso ─────────────────────────────────────────────────────────────
void crear_proceso(uint32_t pid, char* script_path) {


    // Armar el path completo: basepath + "/" + script_path
    char path_completo[512];
    snprintf(path_completo, sizeof(path_completo), "%s/%s", scripts_basepath, script_path);

    // Leer las instrucciones del archivo
    int total = 0;
    char** instrucciones = leer_instrucciones(path_completo, &total);
    if(instrucciones == NULL) {
        log_error(logger, "PID: %d - No se pudieron leer las instrucciones de %s", pid, path_completo);
        return NULL;
    }

    // Crear la estructura del proceso
    t_proceso* proceso = malloc(sizeof(t_proceso));
    proceso->pid                 = pid;
    proceso->instrucciones       = instrucciones;
    proceso->total_instrucciones = total;

    pthread_mutex_lock(&mutex_procesos);
    list_add(lista_procesos, proceso);
    pthread_mutex_unlock(&mutex_procesos);

    // Log obligatorio del enunciado
    log_info(logger, "## PID: %d - Proceso Creado", pid);
    return proceso;
}

// ── buscar_proceso ────────────────────────────────────────────────────────────
// Recorre la lista buscando el proceso con ese PID.
// Devuelve el puntero al contexto, o NULL si no existe.
t_proceso* buscar_proceso(uint32_t pid) {

    pthread_mutex_lock(&mutex_procesos);

    for(int i = 0; i < list_size(lista_procesos); i++) {
        t_proceso* proceso = list_get(lista_procesos, i);
        if(proceso->pid == pid) {
            return proceso;
        }
    }
    
    pthread_mutex_unlock(&mutex_procesos)
    log_error(logger, "PID: %d - Proceso no encontrado", pid);
    return NULL;
}

/*   POR AHORA COMENTADO, EL CHECKPOINT NO PIDE QUE LO FINALICEMOS AUN
// ── finalizar_proceso ─────────────────────────────────────────────────────────
// Libera toda la memoria del contexto y lo saca de la lista.
void finalizar_proceso(int pid) {
    pthread_mutex_lock(&mutex_tabla_procesos);

    bool _mismo_pid(void* e) {
        return ((t_contexto_proceso*)e)->pid == pid;
    }

    // list_remove_by_condition saca el elemento y devuelve el puntero
    t_contexto_proceso* ctx = list_remove_by_condition(tabla_procesos, _mismo_pid);

    pthread_mutex_unlock(&mutex_tabla_procesos);

    if (ctx == NULL) {
        log_error(logger, "finalizar_proceso: PID %d no encontrado", pid);
        return;
    }

    free(ctx->path_instrucciones);
    list_destroy(ctx->tabla_segmentos); // en CK2 está vacía, igual la limpiamos
    free(ctx);
}

*/
