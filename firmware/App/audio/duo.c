#include "duo.h"

#include <string.h>

uint16_t duo_delay_ms(uint8_t stored)
{
    if (!stored)
        return DUO_DELAY_DEFAULT_MS;
    uint32_t ms = (uint32_t)(stored - 1) * DUO_DELAY_STEP_MS;
    return (uint16_t)(ms > DUO_DELAY_MAX_MS ? DUO_DELAY_MAX_MS : ms);
}

uint8_t duo_delay_store(uint16_t ms)
{
    if (ms > DUO_DELAY_MAX_MS)
        ms = DUO_DELAY_MAX_MS;
    return (uint8_t)((ms + DUO_DELAY_STEP_MS / 2) / DUO_DELAY_STEP_MS + 1);
}

void duo_init(duo_t *d, int16_t *ring, uint32_t cap)
{
    memset(d, 0, sizeof *d);
    memset(ring, 0, (size_t)cap * 2 * sizeof ring[0]);   /* avant le premier son : du silence */
    d->ring = ring;
    d->cap = cap;
}

void duo_flush(duo_t *d)
{
    memset(d->ring, 0, (size_t)d->cap * 2 * sizeof d->ring[0]);
}

/* Voie jouée par le poste, et par l'enceinte, dans chaque mode */
static uint8_t local_of(uint8_t mode)
{
    return mode == DUO_LEFT ? 1 : mode == DUO_RIGHT ? 2 : 0;
}

static uint8_t remote_of(uint8_t mode)
{
    return mode == DUO_LEFT ? 2 : mode == DUO_RIGHT ? 1 : 0;
}

void duo_set(duo_t *d, uint32_t delay_frames, duo_mode_t mode)
{
    d->want_delay = delay_frames;
    d->want_mode = (uint8_t)((unsigned)mode < DUO_MODES ? mode : DUO_OFF);
}

/* Une trame réduite à sa voie : la voie gardée est recopiée dans les deux, pour l'ampli mono du
 * poste (qui les additionne) comme pour une enceinte stéréo (qui la joue des deux côtés) */
static inline void pick(uint8_t side, int16_t l, int16_t r, int32_t *ol, int32_t *or)
{
    *ol = side == 2 ? r : l;
    *or = side == 1 ? l : r;
}

void duo_local(duo_t *d, int16_t *pcm, uint32_t n)
{
    const uint32_t mask = d->cap - 1;
    if (!n || n >= d->cap)
        return;
    uint32_t want = d->want_delay, side = local_of(d->want_mode);
    if (want > d->cap - n)
        want = d->cap - n;      /* au-delà, on relirait ce bloc-ci */
    /* le bloc entre dans l'anneau, puis ressort avec son retard : nul, c'est lui-même */
    for (uint32_t i = 0; i < n; i++) {
        int16_t *w = &d->ring[((d->wr + i) & mask) * 2];
        w[0] = pcm[2 * i];
        w[1] = pcm[2 * i + 1];
    }
    bool change = want != d->delay || side != d->local;
    for (uint32_t i = 0; i < n; i++) {
        const int16_t *a = &d->ring[((d->wr + i - d->delay) & mask) * 2];
        int32_t l, r;
        pick(d->local, a[0], a[1], &l, &r);
        if (change) {
            /* fondu de l'ancien réglage vers le nouveau, sur la durée du bloc : pas de claquement
             * quand on déplace le curseur ou qu'on change de mode */
            const int16_t *b = &d->ring[((d->wr + i - want) & mask) * 2];
            int32_t nl, nr;
            pick((uint8_t)side, b[0], b[1], &nl, &nr);
            l += (nl - l) * (int32_t)(i + 1) / (int32_t)n;
            r += (nr - r) * (int32_t)(i + 1) / (int32_t)n;
        }
        pcm[2 * i] = (int16_t)l;
        pcm[2 * i + 1] = (int16_t)r;
    }
    d->wr += n;
    d->delay = want;
    d->local = (uint8_t)side;
}

void duo_remote(duo_t *d, int16_t *pcm, uint32_t n)
{
    uint8_t side = remote_of(d->want_mode);
    if (!n || (!side && !d->remote))
        return;                 /* les deux voies, comme avant : rien à faire */
    bool change = side != d->remote;
    for (uint32_t i = 0; i < n; i++) {
        int32_t l, r;
        pick(d->remote, pcm[2 * i], pcm[2 * i + 1], &l, &r);
        if (change) {
            int32_t nl, nr;
            pick(side, pcm[2 * i], pcm[2 * i + 1], &nl, &nr);
            l += (nl - l) * (int32_t)(i + 1) / (int32_t)n;
            r += (nr - r) * (int32_t)(i + 1) / (int32_t)n;
        }
        pcm[2 * i] = (int16_t)l;
        pcm[2 * i + 1] = (int16_t)r;
    }
    d->remote = side;
}
