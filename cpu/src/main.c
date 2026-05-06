#include <utils/utils.h>
#include <cpu.h>
#include <instrucciones.h>
#include <mmu.h>
#include <commons/string.h>

int tam_max_segmento; 

int main(int argc, char* argv[]){

    if(argc < 3){
        fprintf(stderr, "Uso: %s [PATH_CONFIG]\n", argv[0]);
        return 1;
    }

    inicializar_cpu(argv[1], argv[2]);
    log_info(logger_cpu, "CPU %s Iniciada correctamente", cpu_id); //acá necesito mandar el handshake para q el kernel sepa que cpu es. de momento lo dejo asi.

    //conexiones
    conectar_servidores();
    tam_max_segmento = config_get_int_value(config_cpu, "TAM_MAX_SEGMENTO");

    //hilo de escucha para memory sticks
    pthread_t hilo_memory;
    pthread_create(&hilo_memory, NULL, escuchar_kernel_memory, NULL);
    pthread_detach(hilo_memory);

    //hilo de interrupciones
    pthread_t thread_interrupt;
    pthread_create(&thread_interrupt, NULL, hilo_escucha_interrupciones, (void*)&fd_kernel_interrupt);
    pthread_detach(thread_interrupt);

    while(1){
        log_info(logger_cpu, "Esperando proceso del Kernel...");
        //todavia no implementé el ciclo de instruccion, asi que de momento queda en bucel.
        sleep(10);
    }

    return 0;
}