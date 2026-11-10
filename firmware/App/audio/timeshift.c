#include "timeshift.h"

#include <string.h>

#include "FreeRTOS.h"
#include "semphr.h"

#define TS_BYTES (16u * 1024u * 1024u)
/* Index des AU (positions de début) : 40 ms par AU au minimum → 24 min ≈ 36 000 AU */
#define TS_INDEX 65536u

static uint8_t data[TS_BYTES] __attribute__((section(".sdram"), aligned(32)));
static uint32_t index_pos[TS_INDEX] __attribute__((section(".sdram")));
static SemaphoreHandle_t lock;

/* Numéros d'AU croissants : [oldest, head) disponibles ; reader dans [oldest, head] */
static uint32_t oldest, head, reader;
static uint32_t write_pos;      /* octet suivant, modulo TS_BYTES */
static uint32_t used_bytes;

#define HDR 3   /* fmt, len (16 bits LE) */

void ts_init(void)
{
    lock = xSemaphoreCreateMutex();
    ts_reset();
}

void ts_reset(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    oldest = head = reader = 0;
    write_pos = used_bytes = 0;
    xSemaphoreGive(lock);
}

static void copy_in(uint32_t pos, const uint8_t *src, uint32_t n)
{
    uint32_t first = TS_BYTES - pos;
    if (first >= n) {
        memcpy(&data[pos], src, n);
    } else {
        memcpy(&data[pos], src, first);
        memcpy(data, src + first, n - first);
    }
}

static void copy_out(uint8_t *dst, uint32_t pos, uint32_t n)
{
    uint32_t first = TS_BYTES - pos;
    if (first >= n) {
        memcpy(dst, &data[pos], n);
    } else {
        memcpy(dst, &data[pos], first);
        memcpy(dst + first, data, n - first);
    }
}

static uint32_t entry_size(uint32_t au)
{
    uint8_t h[HDR];
    copy_out(h, index_pos[au % TS_INDEX], HDR);
    return HDR + (h[1] | (uint32_t)h[2] << 8);
}

static void drop_oldest(void)
{
    used_bytes -= entry_size(oldest);
    if (reader == oldest)
        reader++;
    oldest++;
}

void ts_write(const uint8_t *au, uint16_t len, uint8_t fmt)
{
    if (len == 0 || len > TS_AU_MAX)
        return;
    uint32_t need = HDR + len;
    xSemaphoreTake(lock, portMAX_DELAY);
    while (head != oldest && (used_bytes + need > TS_BYTES || head - oldest >= TS_INDEX - 1))
        drop_oldest();
    uint8_t h[HDR] = {fmt, (uint8_t)len, (uint8_t)(len >> 8)};
    index_pos[head % TS_INDEX] = write_pos;
    copy_in(write_pos, h, HDR);
    copy_in((write_pos + HDR) % TS_BYTES, au, len);
    write_pos = (write_pos + need) % TS_BYTES;
    used_bytes += need;
    head++;
    xSemaphoreGive(lock);
}

uint16_t ts_read(uint8_t *au, uint8_t *fmt)
{
    uint16_t len = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (reader < oldest)
        reader = oldest;
    if (reader != head) {
        uint32_t pos = index_pos[reader % TS_INDEX];
        uint8_t h[HDR];
        copy_out(h, pos, HDR);
        len = h[1] | (uint16_t)h[2] << 8;
        *fmt = h[0];
        copy_out(au, (pos + HDR) % TS_BYTES, len);
        reader++;
    }
    xSemaphoreGive(lock);
    return len;
}

uint32_t ts_delay_aus(void)
{
    return head - reader;
}

uint32_t ts_buffered_aus(void)
{
    return head - oldest;
}

void ts_seek_back(uint32_t aus)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (aus > head - oldest)
        aus = head - oldest;
    reader = head - aus;
    xSemaphoreGive(lock);
}
