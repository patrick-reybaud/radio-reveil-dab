/* CRC-16 utilisés par le DAB (ETSI EN 300 401 / TS 102 563). */
#include "dab_crc.h"

static uint16_t ccitt_table[256];
static uint16_t fire_table[256];
static bool tables_ready;

static void make_table(uint16_t *table, uint16_t poly)
{
    for (int i = 0; i < 256; i++) {
        uint16_t c = (uint16_t)(i << 8);
        for (int b = 0; b < 8; b++)
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ poly) : (uint16_t)(c << 1);
        table[i] = c;
    }
}

static void init_tables(void)
{
    make_table(ccitt_table, 0x1021);
    make_table(fire_table, 0x782F);
    tables_ready = true;
}

static uint16_t crc_run(const uint16_t *table, const uint8_t *data, size_t len, uint16_t crc)
{
    for (size_t i = 0; i < len; i++)
        crc = (uint16_t)((crc << 8) ^ table[(crc >> 8) ^ data[i]]);
    return crc;
}

uint16_t dab_crc16(const uint8_t *data, size_t len, uint16_t crc)
{
    if (!tables_ready)
        init_tables();
    return crc_run(ccitt_table, data, len, crc);
}

bool dab_crc_ccitt_ok(const uint8_t *block, size_t len)
{
    if (len < 2)
        return false;
    uint16_t crc = (uint16_t)(dab_crc16(block, len - 2, 0xFFFF) ^ 0xFFFF);
    return crc == (uint16_t)(block[len - 2] << 8 | block[len - 1]);
}

bool dab_firecode_ok(const uint8_t *sf)
{
    if (!tables_ready)
        init_tables();
    uint16_t crc = crc_run(fire_table, sf + 2, 9, 0);
    return crc == (uint16_t)(sf[0] << 8 | sf[1]);
}
