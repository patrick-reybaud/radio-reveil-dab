/* Essai sur le poste de la lecture de l'Open API de Radio France (esp32/main/rpapi.c).
 *
 *   test_api                       cas écrits à la main
 *   test_api query <station> <début> <fin> | <émission> <suite ou ->    demande, telle que le modem l'envoie
 *   test_api day <f.json> <début> <fin> | show <f.json>    vraie réponse, affichée
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rpapi.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

static int n_items, verbose;
static rpapi_item_t last;
static char last_title[300], last_show[300], last_url[400], last_su[200];

static void on_item(void *ctx, const rpapi_item_t *it)
{
    (void)ctx;
    n_items++;
    last = *it;
    rpapi_clean(last_title, sizeof last_title, it->title);
    rpapi_clean(last_show, sizeof last_show, it->show);
    snprintf(last_url, sizeof last_url, "%s", it->url);
    snprintf(last_su, sizeof last_su, "%s", it->show_url);
    if (verbose)
        printf("%lld  %5u s  %-34.34s | %.70s\n", (long long)it->start, it->duration, last_show, last_title);
}

static char *slurp(const char *f)
{
    FILE *h = fopen(f, "rb");
    if (!h)
        exit(2);
    fseek(h, 0, SEEK_END);
    long n = ftell(h);
    rewind(h);
    char *b = malloc((size_t)n + 1);
    b[fread(b, 1, (size_t)n, h)] = 0;
    fclose(h);
    return b;
}

int main(int argc, char **argv)
{
    rpapi_result_t r;
    if (argc > 3 && !strcmp(argv[1], "query")) {
        /* corps exact de la demande du modem, pour l'essayer sur la vraie API */
        char b[512];
        if (argc > 4 ? !rpapi_day_query(b, sizeof b, argv[2], atoll(argv[3]), atoll(argv[4]))
                     : !rpapi_show_query(b, sizeof b, argv[2], strcmp(argv[3], "-") ? argv[3] : ""))
            return 1;
        puts(b);
        return 0;
    }
    if (argc > 2) {
        verbose = 1;
        char *j = slurp(argv[2]);
        bool ok = !strcmp(argv[1], "day") ? rpapi_day_parse(j, atoll(argv[3]), atoll(argv[4]), on_item, NULL, &r)
                                          : rpapi_show_parse(j, on_item, NULL, &r);
        printf("%s : %d réécoutables, %d sans fichier, suite « %s »\n", ok ? "lu" : "REFUSÉ", r.items, r.hidden, r.cursor);
        free(j);
        return !ok;
    }

    char q[512];
    CHECK(rpapi_day_query(q, sizeof q, "FRANCEBLEU_PROVENCE", 1797289200, 1797300000));
    CHECK(strstr(q, "start: 1797289200, end: 1797300000, station: FRANCEBLEU_PROVENCE)"));
    CHECK(!rpapi_day_query(q, sizeof q, "X) { id }", 0, 1));
    CHECK(!rpapi_day_query(q, 40, "FIP", 0, 1));
    CHECK(rpapi_show_query(q, sizeof q, "https://x.fr/a-b", ""));
    CHECK(strstr(q, "(url: \\\"https://x.fr/a-b\\\", first: 20) {"));
    CHECK(rpapi_show_query(q, sizeof q, "https://x.fr/a-b", "MjA="));
    CHECK(strstr(q, "first: 20, after: \\\"MjA=\\\") {"));
    CHECK(!rpapi_show_query(q, sizeof q, "https://x.fr/\"", ""));
    CHECK(!rpapi_show_query(q, sizeof q, "", ""));

    static const char day[] =
        "{\"data\":{\"grid\":[null,{},"
        "{\"start\":90,\"diffusion\":{\"title\":\"avant\",\"podcastEpisode\":{\"url\":\"u0\",\"duration\":5}}},"
        "{\"start\":100,\"diffusion\":{\"title\":\" Le\\tjournal\\u00a0de \\n 7h \",\"show\":{\"title\":\"Journal \",\"url\":\"s1\"},"
        "\"podcastEpisode\":{\"url\":\"u1\",\"duration\":778}}},"
        "{\"start\":120,\"diffusion\":{\"title\":\"sans\",\"show\":null,\"podcastEpisode\":null}},"
        "{\"start\":130,\"diffusion\":null},"
        "{\"start\":200,\"diffusion\":{\"title\":\"après\",\"podcastEpisode\":{\"url\":\"u2\"}}}]}}";
    n_items = 0;
    CHECK(rpapi_day_parse(day, 100, 200, on_item, NULL, &r));
    CHECK(r.items == 1 && r.hidden == 1 && n_items == 1 && last.start == 100 && last.duration == 778);
    CHECK(!strcmp(last_title, "Le journal de 7h") && !strcmp(last_show, "Journal") && !strcmp(last_url, "u1") && !strcmp(last_su, "s1"));
    CHECK(!rpapi_day_parse("{\"errors\":[{\"message\":\"x\"}],\"data\":null}", 0, 1, on_item, NULL, &r));
    CHECK(!rpapi_day_parse("{\"data\":{\"grid\":[{\"start\":1", 0, 9, on_item, NULL, &r));
    CHECK(!rpapi_day_parse("", 0, 9, on_item, NULL, &r));
    CHECK(rpapi_day_parse("{\"data\":{\"grid\":[]}}", 0, 9, on_item, NULL, &r) && !r.items && !r.hidden);

    n_items = 0;
    CHECK(rpapi_show_parse("{\"data\":{\"diffusionsOfShowByUrl\":{\"edges\":[{\"cursor\":\"MQ==\",\"node\":{\"title\":\"a\","
                           "\"published_date\":\"1797426240\",\"podcastEpisode\":{\"url\":\"u\",\"duration\":2754}}}]}}}",
                           on_item, NULL, &r));
    CHECK(n_items == 1 && last.start == 1797426240 && last.duration == 2754 && !r.cursor[0]);   /* page incomplète */

    char c[8];
    rpapi_clean(c, sizeof c, "aaaaaaéé");   /* le é ne tient pas : pas de demi-caractère */
    CHECK(!strcmp(c, "aaaaaa"));
    rpapi_clean(c, sizeof c, "\xC3");
    CHECK(strlen(c) <= 1);
    rpapi_clean(c, sizeof c, "   ");
    CHECK(!c[0]);

    CHECK(rpapi_id3_size((const uint8_t *)"ID3\x03\x00\x00\x00\x0A\x24\x18") == ((0x0Au << 14 | 0x24u << 7 | 0x18u) + 10));
    CHECK(rpapi_id3_size((const uint8_t *)"\xFF\xFB\x90\x00______") == 0);
    CHECK(rpapi_mp3_rate((const uint8_t *)"\xFF\xFB\x90\x00") == 16000);
    CHECK(rpapi_mp3_rate((const uint8_t *)"\xFF\xFB\x90\x40") == 16000);
    CHECK(rpapi_mp3_rate((const uint8_t *)"\xFF\xF3\x80\x00") == 8000);    /* MPEG 2, 64 kbit/s */
    CHECK(rpapi_mp3_rate((const uint8_t *)"ID3\x03") == 0);
    CHECK(rpapi_mp3_rate((const uint8_t *)"\xFF\xFB\xF0\x00") == 0);
    printf(fails ? "API : %d échecs\n" : "API : tout passe\n", fails);
    return fails != 0;
}
