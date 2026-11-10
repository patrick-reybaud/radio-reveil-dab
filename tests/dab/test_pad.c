/* Décodage PAD : DLS, DL Plus et MOT à partir des AU de gen_pad.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dab_pad.h"
#include "test.h"

static char got[4096];
static size_t got_len;
static uint8_t *image;
static size_t image_len;
static int image_ok;

static void on_dls(void *ctx, const char *text, const char *artist, const char *title)
{
    (void)ctx;
    got_len += (size_t)snprintf(got + got_len, sizeof(got) - got_len, "dls %s|%s|%s\n", text, artist, title);
}

static void on_slide(void *ctx, dab_slide_type_t type, const uint8_t *data, size_t len, const char *name)
{
    (void)ctx;
    got_len += (size_t)snprintf(got + got_len, sizeof(got) - got_len, "slide %d %zu %s\n", type, len, name);
    image_ok = len == image_len && memcmp(data, image, len) == 0;
}

static uint8_t *load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = calloc(1, *len + 1);
    if (fread(buf, 1, *len, f) != *len)
        *len = 0;
    fclose(f);
    return buf;
}

static dab_pad_t pad;

int main(int argc, char **argv)
{
    if (argc < 4)
        return 2;
    size_t alen, elen;
    uint8_t *aus = load(argv[1], &alen), *exp = load(argv[2], &elen);
    image = load(argv[3], &image_len);
    CHECK(aus && exp && image);

    dab_pad_callbacks_t cb = {on_dls, on_slide, NULL};
    dab_pad_init(&pad, &cb);
    int n = 0;
    for (size_t p = 0; p + 2 <= alen; n++) {
        size_t len = (size_t)(aus[p] | aus[p + 1] << 8);
        dab_pad_feed_au(&pad, aus + p + 2, len);
        p += 2 + len;
    }
    if (strcmp(got, (const char *)exp) != 0) {
        fprintf(stderr, "--- attendu\n%s--- obtenu\n%s", (const char *)exp, got);
        test_failures++;
    }
    CHECK(image_ok);
    CHECK_EQ(pad.dg_crc_bad, 1);
    CHECK_EQ(pad.slide_count, 1);

    /* Après reset : plus rien, callbacks conservés */
    dab_pad_reset(&pad);
    CHECK_EQ(pad.text[0], 0);
    CHECK(pad.cb.on_dls == on_dls);

    /* Entrées malformées : pas de plantage */
    static uint8_t junk[600];
    for (int i = 0; i < 2000; i++) {
        size_t len = (size_t)(rand() % (int)sizeof(junk));
        for (size_t k = 0; k < len; k++)
            junk[k] = (uint8_t)rand();
        junk[0] = 0x80;
        dab_pad_feed_au(&pad, junk, len);
    }

    if (!test_failures)
        printf("pad : %d AU, DLS + DL Plus + image MOT de %zu octets OK\n", n, image_len);
    free(aus);
    free(exp);
    free(image);
    return test_failures != 0;
}
