/* Flash externe simulée (storage/extflash.h) : un fichier creux de 128 Mo dans $RADIO_SIM_DIR ou
 * ~/.radio-reveil-sim, vu en mémoire. Elle se comporte comme la vraie : un effacement met des 1,
 * une écriture ne peut que passer des bits de 1 à 0. Le fichier garde les octets inversés : neuf
 * (des zéros, sans place prise sur le disque), il se lit comme une flash effacée. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "extflash.h"

#define SIZE (128u * 1024u * 1024u)

static uint8_t *mem;

bool extflash_open(void)
{
    if (mem)
        return true;
    const char *dir = getenv("RADIO_SIM_DIR");
    char def[512], path[600];
    if (!dir) {
        snprintf(def, sizeof def, "%s/.radio-reveil-sim", getenv("HOME") ? getenv("HOME") : ".");
        dir = def;
    }
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/flash_externe.bin", dir);
    int fd = open(path, O_RDWR | O_CREAT, 0644);
    if (fd < 0)
        return false;
    if (ftruncate(fd, SIZE) != 0) {
        close(fd);
        return false;
    }
    void *p = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        return false;
    mem = p;
    return true;
}

bool extflash_read(uint32_t addr, void *buf, uint32_t n)
{
    if (!extflash_open() || addr > SIZE || n > SIZE - addr)
        return false;
    for (uint32_t i = 0; i < n; i++)
        ((uint8_t *)buf)[i] = (uint8_t)~mem[addr + i];
    return true;
}

int extflash_read_try(uint32_t addr, void *buf, uint32_t n, uint32_t wait_ms)
{
    (void)wait_ms;
    return extflash_read(addr, buf, n) ? 1 : 0;
}

bool extflash_write(uint32_t addr, const void *buf, uint32_t n)
{
    if (!extflash_open() || addr > SIZE || n > SIZE - addr || (n & 1u))
        return false;
    for (uint32_t i = 0; i < n; i++)
        mem[addr + i] |= (uint8_t)~((const uint8_t *)buf)[i];
    return true;
}

bool extflash_erase(uint32_t addr, extflash_erase_t size)
{
    uint32_t n = size == EXTFLASH_ERASE_8K ? 0x2000u : 0x20000u;
    addr &= ~(n - 1u);
    if (!extflash_open() || addr > SIZE - n)
        return false;
    memset(mem + addr, 0, n);
    return true;
}

void extflash_read_id(uint8_t id[6])
{
    memset(id, 0, 6);
}
