/* Appels système minimaux pour newlib-nano (_write est dans App/drivers/log.c). */
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>

#include "FreeRTOS.h"
#include "task.h"

int _close(int fd) { (void)fd; return -1; }
int _fstat(int fd, struct stat *st) { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd) { (void)fd; return 1; }
int _lseek(int fd, int off, int dir) { (void)fd; (void)off; (void)dir; return 0; }
int _read(int fd, char *ptr, int len) { (void)fd; (void)ptr; (void)len; return 0; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
int _getpid(void) { return 1; }
void _exit(int status) { (void)status; for (;;) { } }

/* Tas newlib entre la fin du .bss et la limite réservée par le script de lien */
void *_sbrk(ptrdiff_t incr)
{
    extern char end;
    extern uint32_t _Min_Heap_Size;
    static char *heap_end;
    char *limit = &end + (uint32_t)&_Min_Heap_Size;
    if (!heap_end)
        heap_end = &end;
    if (heap_end + incr > limit) {
        errno = ENOMEM;
        return (void *)-1;
    }
    char *prev = heap_end;
    heap_end += incr;
    return prev;
}

/* newlib malloc n'est pas réentrant par défaut : on le protège par le planificateur */
void __malloc_lock(struct _reent *r) { (void)r; vTaskSuspendAll(); }
void __malloc_unlock(struct _reent *r) { (void)r; xTaskResumeAll(); }
