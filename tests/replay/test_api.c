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

static int n_shows;
static char show_titles[RPAPI_SHOWS][64], show_urls[RPAPI_SHOWS][96];

static void on_show(void *ctx, const char *title, const char *url)
{
    (void)ctx;
    if (n_shows < RPAPI_SHOWS) {
        snprintf(show_titles[n_shows], sizeof show_titles[0], "%s", title);
        snprintf(show_urls[n_shows], sizeof show_urls[0], "%s", url);
    }
    n_shows++;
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
    /* --- recherche par mots : liste des émissions d'une station, titres comparés sans accents --- */
    CHECK(rpapi_shows_query(q, sizeof q, "FRANCEINTER", ""));
    CHECK(strstr(q, "{ shows(station: FRANCEINTER, first: 100) { edges { cursor node { title url } } } }"));
    CHECK(rpapi_shows_query(q, sizeof q, "FRANCEINTER", "MDA1N2U3M2QtYzMzYS00ZWNhLTgxYzYtOTg2N2E5NGI0YWU4"));
    CHECK(strstr(q, "first: 100, after: \\\"MDA1N2U3M2QtYzMzYS00ZWNhLTgxYzYtOTg2N2E5NGI0YWU4\\\") {"));
    CHECK(!rpapi_shows_query(q, sizeof q, "FRANCE INTER", "") && !rpapi_shows_query(q, sizeof q, "FIP", "a\"b"));
    CHECK(!rpapi_shows_query(q, 60, "FRANCEINTER", ""));

    /* trois lignes d'une vraie réponse (19/12/2026), puis des pages fabriquées */
    static const char shows3[] =
        "{\"data\":{\"shows\":{\"edges\":[{\"cursor\":\"MDA1N2U3M2QtYzMzYS00ZWNhLTgxYzYtOTg2N2E5NGI0YWU4\",\"node\":{\"id\":"
        "\"0057e73d-c33a-4eca-81c6-9867a94b4ae8_1\",\"title\":\"Des vies françaises\",\"url\":"
        "\"https://www.franceinter.fr/franceinter/podcasts/des-vies-francaises\"}},{\"cursor\":"
        "\"MDA3NDQ5YzQtYjg5NC00ZjdmLThiZWMtMzcyOTczNjFkZmNi\",\"node\":{\"title\":\"Les décolonisations africaines\","
        "\"url\":\"https://www.franceinter.fr/franceinter/podcasts/les-decolonisations-africaines\"}},{\"cursor\":\"x\","
        "\"node\":{\"title\":\"sans adresse\",\"url\":null}},{\"cursor\":\"MDBjYzU1OTItMTUwMi00YTBjLTk0NGItZjNjNDc0YjAwMWI3\","
        "\"node\":{\"title\":\"La victoire en chantant\",\"url\":\"https://www.franceinter.fr/franceinter/podcasts/la-victoire-en-chantant\"}}]}}}";
    char cur[RPAPI_CURSOR_MAX];
    int count = -1;
    n_shows = 0;
    CHECK(rpapi_shows_parse(shows3, on_show, NULL, &count, cur, sizeof cur));
    CHECK(count == 4 && n_shows == 3 && !cur[0]);            /* page incomplète : la dernière */
    CHECK(!strcmp(show_titles[0], "Des vies françaises") && strstr(show_urls[2], "la-victoire-en-chantant"));
    {
        /* page pleine : la suite se demande après le dernier curseur */
        char *big = malloc(RPAPI_SHOWS * 96 + 64), *p = big;
        p += sprintf(p, "{\"data\":{\"shows\":{\"edges\":[");
        for (int i = 0; i < RPAPI_SHOWS; i++)
            p += sprintf(p, "%s{\"cursor\":\"c%03d\",\"node\":{\"title\":\"Émission %d\",\"url\":\"https://x.fr/e%d\"}}", i ? "," : "",
                         i, i, i);
        sprintf(p, "]}}}");
        n_shows = 0;
        CHECK(rpapi_shows_parse(big, on_show, NULL, &count, cur, sizeof cur));
        CHECK(count == RPAPI_SHOWS && n_shows == RPAPI_SHOWS && !strcmp(cur, "c099"));
        free(big);
    }
    CHECK(!rpapi_shows_parse("{\"errors\":[{\"message\":\"First param must be <= 100\"}],\"data\":null}", on_show, NULL, &count,
                             cur, sizeof cur));
    CHECK(!rpapi_shows_parse("{\"data\":{\"shows\":{\"edges\":[{\"cur", on_show, NULL, &count, cur, sizeof cur) && !count);

    char f[64], g[64];
    rpapi_fold(f, sizeof f, "  L'Heure bleue — Écouter, ÇÀ & là !  ");
    CHECK(!strcmp(f, "l heure bleue ecouter ca la"));
    rpapi_fold(f, sizeof f, "Affaires sensibles");
    rpapi_fold(g, sizeof g, "affaire sens");
    CHECK(rpapi_match(f, g));                                /* chaque mot commence un mot du titre */
    rpapi_fold(g, sizeof g, "SENSIBLES  Affaires");
    CHECK(rpapi_match(f, g));                                /* l'ordre ne compte pas */
    rpapi_fold(g, sizeof g, "ensibles");
    CHECK(!rpapi_match(f, g));                               /* le milieu d'un mot ne suffit pas */
    rpapi_fold(g, sizeof g, "affaires étrangères");
    CHECK(!rpapi_match(f, g));
    rpapi_fold(g, sizeof g, " ' - ");
    CHECK(!g[0] && !rpapi_match(f, g));                      /* rien à chercher : rien de trouvé */
    rpapi_fold(f, sizeof f, "Œuvres d’Antonín Dvořák, Straße, Æsop, garçon’s");
    CHECK(!strcmp(f, "oeuvres d antonin dvorak strasse aesop garcon s"));
    rpapi_fold(f, sizeof f, "Le 7/9.30 du week-end");
    rpapi_fold(g, sizeof g, "7 week");
    CHECK(!strcmp(f, "le 7 9 30 du week end") && rpapi_match(f, g));
    rpapi_fold(f, 6, "abcdéfgh");                            /* trop long : coupé proprement */
    CHECK(!strcmp(f, "abcde"));
    rpapi_fold(f, sizeof f, "ab\xC3");                       /* séquence tronquée : pas de débordement */
    CHECK(!strcmp(f, "ab"));
    rpapi_fold(f, 1, "abc");
    CHECK(!f[0]);

    printf(fails ? "API : %d échecs\n" : "API : tout passe\n", fails);
    return fails != 0;
}
