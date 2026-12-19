#include "blob.h"

#include <string.h>

#define BLOB_MAGIC 0x52524256u  /* "RRBV" */
#define BLOB_MAX 32768   /* base des stations : 160 × 140 octets */

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t reserved;
    uint32_t len;
    uint32_t crc;
} blob_hdr_t;

static uint8_t blob_buf[sizeof(blob_hdr_t) + BLOB_MAX];

uint32_t blob_crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

bool blob_load(store_key_t key, uint16_t ver, void *data, size_t len)
{
    if (len > BLOB_MAX)
        return false;
    size_t n = storage_read(key, blob_buf, sizeof(blob_hdr_t) + len);
    blob_hdr_t hdr;
    if (n != sizeof(hdr) + len)
        return false;
    memcpy(&hdr, blob_buf, sizeof(hdr));
    if (hdr.magic != BLOB_MAGIC || hdr.ver != ver || hdr.len != len
        || hdr.crc != blob_crc32(blob_buf + sizeof(hdr), len))
        return false;
    memcpy(data, blob_buf + sizeof(hdr), len);
    return true;
}

size_t blob_load_max(store_key_t key, uint16_t ver, void *data, size_t max)
{
    if (max > BLOB_MAX)
        return 0;
    size_t n = storage_read(key, blob_buf, sizeof(blob_hdr_t) + max);
    blob_hdr_t hdr;
    if (n < sizeof(hdr))
        return 0;
    memcpy(&hdr, blob_buf, sizeof(hdr));
    if (hdr.magic != BLOB_MAGIC || hdr.ver != ver || hdr.len != n - sizeof(hdr)
        || hdr.crc != blob_crc32(blob_buf + sizeof(hdr), hdr.len))
        return 0;
    memcpy(data, blob_buf + sizeof(hdr), hdr.len);
    return hdr.len;
}

bool blob_save(store_key_t key, uint16_t ver, const void *data, size_t len)
{
    if (len > BLOB_MAX)
        return false;
    blob_hdr_t hdr = { BLOB_MAGIC, ver, 0, (uint32_t)len, blob_crc32(data, len) };
    memcpy(blob_buf, &hdr, sizeof(hdr));
    memcpy(blob_buf + sizeof(hdr), data, len);
    return storage_write(key, blob_buf, sizeof(hdr) + len);
}
