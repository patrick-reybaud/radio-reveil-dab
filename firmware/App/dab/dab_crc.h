/* CRC-16 utilisés par le DAB (ETSI EN 300 401 / TS 102 563). */
#ifndef DAB_CRC_H
#define DAB_CRC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* CRC-16 CCITT (polynôme 0x1021) brut, sans inversion finale. */
uint16_t dab_crc16(const uint8_t *data, size_t len, uint16_t crc);

/* FIB, AU DAB+, data groups : CRC CCITT (init 0xFFFF, inversé) sur les 2 derniers octets,
 * poids fort en premier. len inclut les 2 octets de CRC. */
bool dab_crc_ccitt_ok(const uint8_t *block, size_t len);

/* Superframe DAB+ : fire code des octets 2..10 comparé aux octets 0..1. */
bool dab_firecode_ok(const uint8_t *sf);

#endif
