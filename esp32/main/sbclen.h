/* Octets d'une trame SBC, d'après sa configuration (norme A2DP, § 12.9). L'encodeur de BTstack ne
 * connaît cette longueur qu'après avoir encodé une première trame et répond zéro jusque-là. Comparée au
 * vrai encodeur, pour toutes les configurations, par tests/btduo (test_sbc). */
#pragma once

#include <stdint.h>

#include "classic/btstack_sbc.h"

static inline uint16_t sbc_frame_len(uint8_t blocks, uint8_t subbands, btstack_sbc_channel_mode_t mode, uint8_t bitpool)
{
    unsigned ch = mode == SBC_CHANNEL_MODE_MONO ? 1 : 2;
    unsigned bits = (unsigned)blocks * bitpool * (mode == SBC_CHANNEL_MODE_DUAL_CHANNEL ? 2 : 1) +
                    (mode == SBC_CHANNEL_MODE_JOINT_STEREO ? subbands : 0);
    return (uint16_t)(4 + 4 * subbands * ch / 8 + (bits + 7) / 8);
}
