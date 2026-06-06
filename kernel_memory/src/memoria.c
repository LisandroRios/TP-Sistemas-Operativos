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
    // 1. Validar que el tamaño no supere segment_max_size
    // 2. Elegir el hueco según allocation_strategy (FIRST, BEST, WORST)
    // 3. Si no hay hueco, pero la suma de todos los huecos alcanza -> Compactar
    // 4. Achicar el hueco elegido, crear el t_segmento y agregarlo a proceso->tabla_segmentos
    return true; 
}