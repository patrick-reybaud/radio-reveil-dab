/* Compare le décodeur de superframes C à dabplus.py (gen_sf.py). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dab_superframe.h"
#include "test.h"

static uint8_t *load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(*len + 1);
    if (fread(buf, 1, *len, f) != *len)
        *len = 0;
    fclose(f);
    return buf;
}

typedef struct {
    const uint8_t *exp;     /* AU attendues */
    size_t pos;
    uint32_t count, total;
    int errors;
    dab_sf_format_t last;
} check_t;

static void on_au(void *ctx, const uint8_t *au, size_t len, const dab_sf_format_t *fmt)
{
    check_t *c = ctx;
    c->last = *fmt;
    if (c->count >= c->total) {
        c->errors++;
        return;
    }
    size_t n = (size_t)(c->exp[c->pos] | c->exp[c->pos + 1] << 8);
    if (n != len || memcmp(c->exp + c->pos + 2, au, len) != 0)
        c->errors++;
    c->pos += 2 + n;
    c->count++;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

static dab_sf_t sf;

static int run(int bitrate, const uint8_t *stream, size_t slen, const uint8_t *exp, size_t chunk)
{
    check_t c = {.exp = exp + 4, .total = rd32(exp)};
    CHECK(dab_sf_init(&sf, (uint16_t)bitrate, on_au, &c));
    for (size_t i = 0; i < slen; i += chunk)
        dab_sf_feed(&sf, stream + i, slen - i < chunk ? slen - i : chunk);
    CHECK_EQ(c.errors, 0);
    CHECK_EQ(c.count, c.total);
    const uint8_t *st = exp + 4;
    for (uint32_t i = 0; i < c.total; i++)
        st += 2 + (st[0] | st[1] << 8);
    CHECK_EQ(sf.stats.superframes, rd32(st));
    CHECK_EQ(sf.stats.rs_fixed, rd32(st + 4));
    CHECK_EQ(sf.stats.rs_failed, rd32(st + 8));
    CHECK_EQ(sf.stats.au_ok, rd32(st + 12));
    CHECK_EQ(sf.stats.au_bad, rd32(st + 16));
    CHECK_EQ(sf.stats.sync_lost, rd32(st + 20));
    CHECK_STR(sf.stats.format, (const char *)st + 24);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage : test_sf débit flux.bin attendu.bin\n");
        return 2;
    }
    int bitrate = atoi(argv[1]);
    size_t slen, elen;
    uint8_t *stream = load(argv[2], &slen), *exp = load(argv[3], &elen);
    CHECK(stream && exp);
    if (run(bitrate, stream, slen, exp, (size_t)bitrate * 3))
        return 1;
    if (run(bitrate, stream, slen, exp, 1000))
        return 1;
    if (run(bitrate, stream, slen, exp, 7))
        return 1;

    /* ADTS identique à dabplus._adts, ASC attendu pour FAAD2 */
    dab_sf_format_t f = {.dac = 1, .sbr = 1, .ps = 0, .stereo = 1, .channels = 2, .core_index = 6, .out_index = 3};
    uint8_t h[7], asc[4];
    dab_sf_adts_header(&f, 100, h);
    static const uint8_t adts[7] = {0xFF, 0xF1, 0x58, 0x80, 0x0D, 0x7F, 0xFC};
    CHECK(memcmp(h, adts, 7) == 0);
    /* AOT 5, sfi 6 (24 kHz), 2 canaux, ext 3 (48 kHz), AOT 2, frameLength 960 */
    CHECK_EQ(dab_sf_asc(&f, asc), 4);
    CHECK_EQ(asc[0], 0x2B); CHECK_EQ(asc[1], 0x11); CHECK_EQ(asc[2], 0x8A); CHECK_EQ(asc[3], 0x00);
    f.sbr = 0; f.core_index = 3;
    CHECK_EQ(dab_sf_asc(&f, asc), 2);
    CHECK_EQ(asc[0], 0x11); CHECK_EQ(asc[1], 0x94);

    printf("superframe %d kbit/s : %u SF, %u AU ok, %u AU err, RS %u corr / %u échecs, %u resync, « %s » OK\n",
           bitrate, sf.stats.superframes, sf.stats.au_ok, sf.stats.au_bad, sf.stats.rs_fixed,
           sf.stats.rs_failed, sf.stats.sync_lost, sf.stats.format);
    free(stream);
    free(exp);
    return test_failures != 0;
}
