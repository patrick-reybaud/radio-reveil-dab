#include "chan.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK() portENTER_CRITICAL(&mux)
#define UNLOCK() portEXIT_CRITICAL(&mux)
#else /* essai sur le Mac (tests/replay) */
#define LOCK()
#define UNLOCK()
#endif

static struct {
    uint8_t *buf;
    uint32_t size;
    uint8_t gen;          /* 0 = arrêté */
    bool eof;
    uint32_t base, wr;    /* octets [base, wr) du flux : écrits, pas encore confirmés */
    bool granted;
    uint32_t want;        /* position attendue par la radio */
    uint32_t sent, sent_n;
    uint32_t undo_sent, undo_n;
} chans[BL_CH_COUNT];
static int last_ch = -1;  /* canal servi par le dernier paquet */

#define NEVER 0xFFFFFFFFu

void chan_init(int ch, uint8_t *buf, uint32_t size)
{
    chans[ch].buf = buf;
    chans[ch].size = size;
}

void chan_open(int ch, uint8_t gen)
{
    LOCK();
    chans[ch].gen = chans[ch].buf ? gen & 0x7F : 0;
    chans[ch].eof = chans[ch].granted = false;
    chans[ch].base = chans[ch].wr = chans[ch].want = 0;
    chans[ch].sent = chans[ch].undo_sent = NEVER;
    chans[ch].sent_n = chans[ch].undo_n = 0;
    UNLOCK();
}

void chan_close(int ch)
{
    chan_open(ch, 0);
}

int chan_write(int ch, uint8_t gen, const uint8_t *data, size_t len)
{
    LOCK();
    if (!gen || chans[ch].gen != gen) {
        UNLOCK();
        return -1;
    }
    uint32_t wr = chans[ch].wr, room = chans[ch].size - (wr - chans[ch].base);
    UNLOCK();
    /* La copie se fait hors du verrou : cette zone n'appartient qu'à l'écrivain tant que wr n'a
     * pas bougé. Si le flux change entre-temps, wr n'est pas avancé et rien n'est envoyé. */
    uint32_t n = len < room ? (uint32_t)len : room;
    uint32_t pos = wr & (chans[ch].size - 1), first = chans[ch].size - pos;
    if (first > n)
        first = n;
    memcpy(chans[ch].buf + pos, data, first);
    memcpy(chans[ch].buf, data + first, n - first);
    LOCK();
    bool same = chans[ch].gen == gen;
    if (same)
        chans[ch].wr = wr + n;
    UNLOCK();
    return same ? (int)n : -1;
}

void chan_finish(int ch, uint8_t gen)
{
    LOCK();
    if (gen && chans[ch].gen == gen)
        chans[ch].eof = true;
    UNLOCK();
}

void chan_grant(uint32_t grant)
{
    int ch = (int)(grant >> 31);
    uint8_t gen = grant >> 24 & 0x7F;
    LOCK();
    if (gen && chans[ch].gen == gen) {
        /* position complétée à partir de ce qu'on garde ; hors de [base, wr] : demande périmée */
        uint32_t d = (grant - chans[ch].base) & 0xFFFFFFu;
        if (d <= chans[ch].wr - chans[ch].base) {
            chans[ch].base += d;
            chans[ch].want = chans[ch].base;
            chans[ch].granted = true;
        }
    }
    UNLOCK();
}

bool chan_fill(uint8_t *pcm)
{
    last_ch = -1;
    for (int ch = 0; ch < BL_CH_COUNT; ch++) {
        LOCK();
        if (!chans[ch].gen || !chans[ch].granted) {
            UNLOCK();
            continue;
        }
        chans[ch].granted = false;
        /* La demande a été écrite avant que la radio ne voie notre dernier paquet : si elle
         * attend encore la position qu'il portait, il est sans doute arrivé, on enchaîne. S'il
         * s'est perdu, sa demande suivante nous ramène en arrière. */
        uint32_t next = chans[ch].want == chans[ch].sent ? chans[ch].sent + chans[ch].sent_n : chans[ch].want;
        uint32_t n = chans[ch].wr - next;
        if (n > BL_DATA_MAX)
            n = BL_DATA_MAX;
        bool end = chans[ch].eof && next + n == chans[ch].wr;
        if (!n && !end) {
            UNLOCK();
            continue;
        }
        bl_data_t h = {
            .stream = bl_stream(ch, chans[ch].gen),
            .flags = end ? BL_DATA_EOF : 0,
            .len = (uint16_t)n,
            .offset = next,
        };
        chans[ch].undo_sent = chans[ch].sent;
        chans[ch].undo_n = chans[ch].sent_n;
        chans[ch].sent = next;
        chans[ch].sent_n = n;
        UNLOCK();
        /* Copie hors du verrou : si un nouveau flux écrase ces octets, le paquet porte encore
         * l'ancien numéro et la radio l'ignore */
        uint32_t pos = next & (chans[ch].size - 1), first = chans[ch].size - pos;
        if (first > n)
            first = n;
        memcpy(pcm, &h, sizeof h);
        memcpy(pcm + sizeof h, chans[ch].buf + pos, first);
        memcpy(pcm + sizeof h + first, chans[ch].buf, n - first);
        last_ch = ch;
        return true;
    }
    return false;
}

void chan_undo(void)
{
    if (last_ch < 0)
        return;
    LOCK();
    chans[last_ch].sent = chans[last_ch].undo_sent;
    chans[last_ch].sent_n = chans[last_ch].undo_n;
    chans[last_ch].granted = true;
    UNLOCK();
    last_ch = -1;
}
