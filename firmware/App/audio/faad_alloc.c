/* Allocation mémoire de FAAD2 (compilé avec -Dmalloc=faad_port_malloc -Dfree=faad_port_free) :
 * tas FreeRTOS, avec comptage pour le diagnostic. */
#include <stddef.h>

#include "FreeRTOS.h"

static size_t total;

void *faad_port_malloc(size_t n)
{
    void *p = pvPortMalloc(n);
    if (p)
        total += n;
    return p;
}

void faad_port_free(void *p)
{
    vPortFree(p);
}

size_t faad_port_allocated(void)
{
    return total;
}
