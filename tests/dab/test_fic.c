/* Compare le décodeur FIC C à dab_test/fic.py (gen_fic.py). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dab_charset.h"
#include "dab_fic.h"
#include "test.h"

static dab_ensemble_t ens;
static char out[8192];

static void dump(const int *feeds, int nfeeds)
{
    size_t n = 0;
#define P(...) n += (size_t)snprintf(out + n, sizeof(out) - n, __VA_ARGS__)
    for (int i = 0; i < nfeeds; i++)
        P("feed %d %d\n", i, feeds[i]);
    if (ens.has_eid)
        P("eid %04X\n", ens.eid);
    else
        P("eid none\n");
    P("label %s\n", ens.label);
    for (int i = 0; i < ens.n_services; i++) {
        const dab_service_t *s = &ens.services[i];
        P("svc %04X subch %d ascty %d pty %d label %s\n", s->sid, s->subch, s->ascty, s->pty, s->label);
    }
    for (int k = 0; k < 64; k++)
        if (ens.bitrate[k])
            P("br %d %d\n", k, ens.bitrate[k]);
    if (ens.has_time)
        P("time %lld %d %d\n", (long long)ens.utc, ens.utc_ms, ens.utc_long);
    else
        P("time none\n");
    if (ens.has_lto)
        P("lto %d\n", ens.lto_min);
    else
        P("lto none\n");
    P("complete %d\n", dab_fic_complete(&ens));
    const dab_service_t *list[64];
    int na = dab_fic_audio_services(&ens, list, 64);
    P("audio ");
    for (int i = 0; i < na; i++)
        P("%s%04X", i ? "," : "", list[i]->sid);
    P("\nfib %u %u\n", ens.fib_ok, ens.fib_bad);
#undef P
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    CHECK(f != NULL);
    static uint8_t fic[DAB_FIC_LEN];
    int feeds[256], nfeeds = 0;
    dab_fic_init(&ens);
    while (nfeeds < 256 && fread(fic, 1, sizeof(fic), f) == sizeof(fic))
        feeds[nfeeds++] = dab_fic_feed(&ens, fic, sizeof(fic));
    fclose(f);
    dump(feeds, nfeeds);

    static char exp[8192];
    f = fopen(argv[2], "rb");
    CHECK(f != NULL);
    size_t n = fread(exp, 1, sizeof(exp) - 1, f);
    exp[n] = 0;
    fclose(f);
    if (strcmp(out, exp) != 0) {
        fprintf(stderr, "--- attendu (Python)\n%s--- obtenu (C)\n%s", exp, out);
        test_failures++;
    }

    /* Labels courts (non gérés par le Python) */
    CHECK_STR(ens.short_label, "MARSEI");
    CHECK_STR(dab_fic_find(&ens, 0xFE43)->short_label, "CHANTE F");
    CHECK_STR(dab_fic_find(&ens, 0xF405)->short_label, "ICI");
    CHECK_STR(ens.label, "MARSEILLE \xc3\xa9T\xc3\x91");

    /* Conversion de jeux de caractères */
    char buf[49];
    static const uint8_t ebu[] = {'C', 0x82, 0x83, 0xA9, 0x00, 'x'};
    dab_to_utf8(DAB_CHARSET_EBU_LATIN, ebu, sizeof(ebu), buf, sizeof(buf));
    CHECK_STR(buf, "C\xc3\xa9\xc3\xa8\xe2\x82\xacx");
    static const uint8_t bad_utf8[] = {'a', 0xC3, 'b'};
    dab_to_utf8(DAB_CHARSET_UTF8, bad_utf8, sizeof(bad_utf8), buf, sizeof(buf));
    CHECK_STR(buf, "a\xef\xbf\xbd" "b");
    dab_to_utf8(DAB_CHARSET_EBU_LATIN, ebu, sizeof(ebu), buf, 4);   /* jamais de caractère coupé */
    CHECK_STR(buf, "C\xc3\xa9");

    if (!test_failures)
        printf("fic : %d FIC, %d services, conforme à fic.py OK\n", nfeeds, ens.n_services);
    return test_failures != 0;
}
