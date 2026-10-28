/* Superframes DAB+ (ETSI TS 102 563) → access units HE-AAC. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "dab_crc.h"
#include "dab_rs.h"
#include "dab_superframe.h"

/* (dac_rate, sbr_flag) → nombre d'AU, début de la 1re AU, index de fréquence du cœur AAC */
static const struct {
    uint8_t num, first, core_index;
} layout[2][2] = {
    {{4, 8, 5}, {2, 5, 8}},     /* dac 0 : 32 kHz ; 16 kHz cœur + SBR */
    {{6, 11, 3}, {3, 6, 6}},    /* dac 1 : 48 kHz ; 24 kHz cœur + SBR */
};

static const uint32_t sample_rates[12] = {
    96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000,
};

#define MAX_AUS 6

bool dab_sf_init(dab_sf_t *sf, uint16_t bitrate, dab_sf_au_cb cb, void *ctx)
{
    memset(sf, 0, offsetof(dab_sf_t, buf));
    if (bitrate == 0 || bitrate % 8 || bitrate > DAB_SF_MAX_BITRATE)
        return false;
    sf->s = bitrate / 8;
    sf->sf_len = (uint16_t)(120 * sf->s);
    sf->cb = cb;
    sf->ctx = ctx;
    return true;
}

/* Débuts des AU (et fin de la dernière) ; retourne le nombre d'AU, 0 si incohérent */
static int au_starts(const dab_sf_t *sf, const uint8_t *d, int *starts)
{
    int dac = (d[2] >> 6) & 1, sbr = (d[2] >> 5) & 1;
    int num = layout[dac][sbr].num, p = 3;
    starts[0] = layout[dac][sbr].first;
    for (int i = 1; i < num; i++) {
        if (i % 2) {
            starts[i] = d[p] << 4 | d[p + 1] >> 4;
        } else {
            starts[i] = (d[p + 1] & 0x0F) << 8 | d[p + 2];
            p += 3;
        }
    }
    starts[num] = 110 * sf->s;
    for (int i = 0; i < num; i++)
        if (starts[i + 1] - starts[i] < 3)
            return 0;
    return num;
}

static bool valid(const dab_sf_t *sf, const uint8_t *d)
{
    int starts[MAX_AUS + 1];
    return dab_firecode_ok(d) && au_starts(sf, d, starts) > 0;
}

/* Corrige en place les s mots RS entrelacés (octet j, j+s, j+2s, ...) */
static void correct(dab_sf_t *sf, uint8_t *d)
{
    uint8_t cw[120];
    for (int j = 0; j < sf->s; j++) {
        for (int i = 0; i < 120; i++)
            cw[i] = d[j + i * sf->s];
        int r = dab_rs_decode(cw, 120);
        if (r < 0) {
            sf->stats.rs_failed++;
        } else if (r > 0) {
            sf->stats.rs_fixed += (uint32_t)r;
            for (int i = 0; i < 120; i++)
                d[j + i * sf->s] = cw[i];
        }
    }
}

static void extract(dab_sf_t *sf, const uint8_t *d)
{
    dab_sf_format_t *f = &sf->fmt;
    dab_sf_stats_t *st = &sf->stats;
    int starts[MAX_AUS + 1];
    int num = au_starts(sf, d, starts);

    st->superframes++;
    f->dac = (d[2] >> 6) & 1;
    f->sbr = (d[2] >> 5) & 1;
    f->stereo = (d[2] >> 4) & 1;
    f->ps = (d[2] >> 3) & 1;
    f->channels = f->stereo ? 2 : 1;
    f->num_aus = (uint8_t)num;
    f->core_index = layout[f->dac][f->sbr].core_index;
    f->out_index = f->dac ? 3 : 5;
    f->core_rate = sample_rates[f->core_index];
    f->out_rate = sample_rates[f->out_index];
    snprintf(st->format, sizeof(st->format), "%s %d kHz %s",
             f->sbr ? (f->ps ? "HE-AACv2" : "HE-AAC") : "AAC-LC",
             f->dac ? 48 : 32, (f->stereo || f->ps) ? "st\xc3\xa9r\xc3\xa9o" : "mono");

    for (int i = 0; i < num; i++) {
        const uint8_t *au = d + starts[i];
        int n = starts[i + 1] - starts[i];
        if (dab_crc_ccitt_ok(au, (size_t)n)) {
            st->au_ok++;
            if (sf->cb)
                sf->cb(sf->ctx, au, (size_t)n - 2, f);
        } else {
            st->au_bad++;
        }
    }
}

static void consume(dab_sf_t *sf, size_t n)
{
    sf->len -= n;
    memmove(sf->buf, sf->buf + n, sf->len);
}

/* Cherche une superframe valide (sans correction). Retourne true si trouvée en tête. */
static bool resync(dab_sf_t *sf)
{
    long last = (long)sf->len - sf->sf_len;
    for (long off = 0; off <= last; off++) {
        if (valid(sf, sf->buf + off)) {
            consume(sf, (size_t)off);
            sf->synced = true;
            return true;
        }
    }
    if (last > 0)
        consume(sf, (size_t)last);
    return false;
}

static void process(dab_sf_t *sf)
{
    for (;;) {
        if (!sf->synced && !resync(sf))
            break;
        if (sf->len < sf->sf_len)
            break;
        correct(sf, sf->buf);
        if (!valid(sf, sf->buf)) {
            sf->synced = false;
            sf->stats.sync_lost++;
            consume(sf, 1);
            continue;
        }
        extract(sf, sf->buf);
        consume(sf, sf->sf_len);
    }
}

void dab_sf_feed(dab_sf_t *sf, const uint8_t *data, size_t len)
{
    if (sf->s == 0)
        return;
    while (len > 0) {
        /* après process(), il reste au plus sf_len octets : la place libre est >= sf_len */
        size_t n = sizeof(sf->buf) - sf->len;
        if (n > len)
            n = len;
        memcpy(sf->buf + sf->len, data, n);
        sf->len += n;
        data += n;
        len -= n;
        process(sf);
    }
}

void dab_sf_adts_header(const dab_sf_format_t *fmt, size_t payload_len, uint8_t out[7])
{
    size_t n = payload_len + 7;
    out[0] = 0xFF;
    out[1] = 0xF1;
    out[2] = (uint8_t)((1 << 6) | (fmt->core_index << 2) | (fmt->channels >> 2));
    out[3] = (uint8_t)(((fmt->channels & 3) << 6) | (n >> 11));
    out[4] = (uint8_t)((n >> 3) & 0xFF);
    out[5] = (uint8_t)(((n & 7) << 5) | 0x1F);
    out[6] = 0xFC;
}

size_t dab_sf_asc(const dab_sf_format_t *fmt, uint8_t out[4])
{
    uint32_t bits = 0;
    int nbits = 0;
#define PUT(v, n) do { bits = bits << (n) | (uint32_t)(v); nbits += (n); } while (0)
    if (fmt->sbr) {
        PUT(fmt->ps ? 29 : 5, 5);           /* audioObjectType : SBR ou PS */
        PUT(fmt->core_index, 4);            /* samplingFrequencyIndex du cœur */
        PUT(fmt->channels, 4);              /* channelConfiguration */
        PUT(fmt->out_index, 4);             /* extensionSamplingFrequencyIndex */
        PUT(2, 5);                          /* audioObjectType du cœur : AAC LC */
    } else {
        PUT(2, 5);
        PUT(fmt->core_index, 4);
        PUT(fmt->channels, 4);
    }
    PUT(1, 1);                              /* frameLengthFlag : 960 échantillons */
    PUT(0, 1);                              /* dependsOnCoreCoder */
    PUT(0, 1);                              /* extensionFlag */
#undef PUT
    size_t len = (size_t)(nbits + 7) / 8;
    bits <<= len * 8 - (size_t)nbits;
    for (size_t i = 0; i < len; i++)
        out[i] = (uint8_t)(bits >> (8 * (len - 1 - i)));
    return len;
}
