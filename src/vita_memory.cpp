#include <stddef.h>

extern "C" {
    // Heap de 160MB (ajustado conforme seu comentário no main)
    // Usamos extern "C" para evitar name mangling, assim o OS acha a variável.
    unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
    
    // Tamanho da stack da thread principal (1MB é um bom padrão)
    unsigned int __vita_main_thread_stack_size = 1 * 1024 * 1024;
}