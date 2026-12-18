#include "rpchan.h"

#include <string.h>

#include "btlink_proto.h"

static const rpchan_ops_t *cb;
static struct {
    uint8_t gen;        /* 0 = rien d'attendu */
    uint8_t last_gen;
    uint32_t next;      /* position du prochain octet attendu */
} chans[BL_CH_COUNT];
static int turn;

void rpchan_init(const rpchan_ops_t *ops)
{
    cb = ops;
    memset(chans, 0, sizeof chans);
}

uint8_t rpchan_open(int ch)
{
    uint8_t g = (uint8_t)(chans[ch].last_gen % 127 + 1);   /* 1 à 127 */
    chans[ch].last_gen = chans[ch].gen = g;
    chans[ch].next = 0;
    return g;
}

void rpchan_close(int ch)
{
    chans[ch].gen = 0;
}

bool rpchan_grant(uint32_t *grant)
{
    /* Les deux canaux à tour de rôle : parcourir une liste ne coupe pas l'écoute */
    for (int i = 0; i < BL_CH_COUNT; i++) {
        int ch = (turn + i) % BL_CH_COUNT;
        /* deux paquets peuvent suivre une demande : celui qu'elle autorise et le précédent, déjà
         * en route */
        if (!chans[ch].gen || !cb->want(ch) || cb->room(ch) < 2u * BL_DATA_MAX)
            continue;
        turn = (ch + 1) % BL_CH_COUNT;
        *grant = bl_grant(bl_stream(ch, chans[ch].gen), chans[ch].next);
        return true;
    }
    return false;
}

bool rpchan_receive(const uint8_t *pcm)
{
    bl_data_t h;
    memcpy(&h, pcm, sizeof h);
    int ch = h.stream >> 7;
    uint8_t gen = h.stream & 0x7F;
    if (!gen || chans[ch].gen != gen || h.len > BL_DATA_MAX || h.offset != chans[ch].next || cb->room(ch) < h.len)
        return false;
    if (h.len) {
        chans[ch].next += h.len;
        cb->data(ch, pcm + sizeof h, h.len);
    }
    if (h.flags & BL_DATA_EOF) {
        chans[ch].gen = 0;
        cb->end(ch);
    }
    return true;
}
