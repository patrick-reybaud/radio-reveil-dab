/* Essai sur le poste de la lecture de l'Open API de Radio France (esp32/main/rpapi.c).
 *
 *   test_api                       cas écrits à la main
 *   test_api query <station> <début> <fin> | <émission> <suite ou ->    demande, telle que le modem l'envoie
 *   test_api day <f.json> <début> <fin> | show <f.json>    vraie réponse, affichée (diffusions désignées par leur page comprises)
 *   test_api page <f.html>                                 adresse du fichier audio lue dans la page d'une diffusion
 *   test_api site <f.json> [page]                          liste d'épisodes du site (« …/__data.json?p=N »), affichée
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rpapi.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

static int n_items, verbose;
static rpapi_item_t last, first;
static char last_title[300], last_show[300], last_url[400], last_su[200], last_page[400];
static char first_title[300], first_page[400];

static void on_item(void *ctx, const rpapi_item_t *it)
{
    (void)ctx;
    n_items++;
    last = *it;
    rpapi_clean(last_title, sizeof last_title, it->title);
    rpapi_clean(last_show, sizeof last_show, it->show);
    snprintf(last_url, sizeof last_url, "%s", it->url);
    snprintf(last_su, sizeof last_su, "%s", it->show_url);
    snprintf(last_page, sizeof last_page, "%s", it->page);
    if (n_items == 1) {
        first = *it;
        strcpy(first_title, last_title);
        strcpy(first_page, last_page);
    }
    if (verbose)
        printf("%lld  %5u s  %s  %-34.34s | %.70s\n", (long long)it->start, it->duration, it->url[0] ? "MP3 " : "page", last_show,
               last_title);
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
    if (argc > 2 && !strcmp(argv[1], "page")) {
        /* la page arrive par morceaux de 1 Ko, comme sur le modem */
        char *h = slurp(argv[2]);
        size_t n = strlen(h), at = 0;
        rpapi_scan_t sc;
        rpapi_media_t kind = RPAPI_MEDIA_NONE;
        rpapi_scan_init(&sc);
        for (; at < n && kind == RPAPI_MEDIA_NONE; at += 1024)
            kind = rpapi_scan(&sc, h + at, n - at < 1024 ? n - at : 1024);
        printf("%s après %zu octets sur %zu : %s\n", kind == RPAPI_MEDIA_M4A ? "M4A" : kind == RPAPI_MEDIA_MP3 ? "MP3" : "rien",
               at < n ? at : n, n, kind != RPAPI_MEDIA_NONE ? sc.url : "");
        free(h);
        return kind == RPAPI_MEDIA_NONE;
    }
    if (argc > 2 && !strcmp(argv[1], "site")) {
        verbose = 1;
        char *j = slurp(argv[2]);
        bool ok = rpapi_site_parse(j, argc > 3 ? (unsigned)atoi(argv[3]) : 1, false, on_item, NULL, &r);
        printf("%s : %d réécoutables, %d sans fichier, suite « %s » ; dernière page : %s\n", ok ? "lu" : "REFUSÉ", r.items, r.hidden,
               r.cursor, last_page);
        free(j);
        return !ok;
    }
    if (argc > 2) {
        verbose = 1;
        char *j = slurp(argv[2]);
        bool ok = !strcmp(argv[1], "day") ? rpapi_day_parse(j, atoll(argv[3]), atoll(argv[4]), true, on_item, NULL, &r)
                                          : rpapi_show_parse(j, true, on_item, NULL, &r);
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
    CHECK(rpapi_day_parse(day, 100, 200, false, on_item, NULL, &r));
    CHECK(r.items == 1 && r.hidden == 1 && n_items == 1 && last.start == 100 && last.duration == 778);
    CHECK(!strcmp(last_title, "Le journal de 7h") && !strcmp(last_show, "Journal") && !strcmp(last_url, "u1") && !strcmp(last_su, "s1"));
    CHECK(!rpapi_day_parse("{\"errors\":[{\"message\":\"x\"}],\"data\":null}", 0, 1, true, on_item, NULL, &r));
    CHECK(!rpapi_day_parse("{\"data\":{\"grid\":[{\"start\":1", 0, 9, false, on_item, NULL, &r));
    CHECK(!rpapi_day_parse("", 0, 9, true, on_item, NULL, &r));
    CHECK(rpapi_day_parse("{\"data\":{\"grid\":[]}}", 0, 9, true, on_item, NULL, &r) && !r.items && !r.hidden);

    /* --- diffusions dont l'API ne donne que la page (vraie réponse du 24/12/2026, raccourcie) :
     * rendues à une radio qui sait lire leur fichier, comptées « sans fichier » pour les autres --- */
    CHECK(rpapi_day_query(q, sizeof q, "FRANCEINTER", 1, 2) && strstr(q, "{ start end diffusion { title url show {"));
    static const char day2[] =
        "{\"data\":{\"grid\":["
        "{\"start\":1797948260,\"end\":1797950360,\"diffusion\":{\"title\":\"Le procès d'Oscar Wilde - Le récit\",\"url\":"
        "\"https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles/affaires-sensibles-le-recit-du-mardi-22-decembre-2026-5070714\","
        "\"show\":{\"title\":\"Affaires sensibles\",\"url\":\"https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles\"},"
        "\"podcastEpisode\":null}},"
        "{\"start\":1797950000,\"end\":1797950900,\"diffusion\":{\"title\":\"avec les deux\",\"url\":\"https://x.fr/p\","
        "\"podcastEpisode\":{\"url\":\"https://x.fr/a.mp3\",\"duration\":870}}},"
        "{\"start\":1797951000,\"end\":1797951100,\"diffusion\":{\"title\":\"ni l'un ni l'autre\",\"url\":null,\"podcastEpisode\":null}},"
        "{\"start\":1797952000,\"end\":1797952100,\"diffusion\":{\"title\":\"page ailleurs\",\"url\":\"http://x.fr/p\",\"podcastEpisode\":null}},"
        "{\"start\":1797953000,\"end\":1797953100,\"diffusion\":{\"title\":\"page piégée\",\"url\":\"https://x.fr/a b\\\"c\",\"podcastEpisode\":null}}"
        "]}}";
    n_items = 0;
    CHECK(rpapi_day_parse(day2, 1797940000, 1797960000, false, on_item, NULL, &r));
    CHECK(r.items == 1 && r.hidden == 4 && !strcmp(last_title, "avec les deux") && !strcmp(last_url, "https://x.fr/a.mp3") && !last_page[0]);
    CHECK(last.duration == 870);
    n_items = 0;
    CHECK(rpapi_day_parse(day2, 1797940000, 1797950000, true, on_item, NULL, &r));
    CHECK(r.items == 1 && r.hidden == 0 && n_items == 1 && !last_url[0] && strstr(last_page, "le-recit-du-mardi-22-decembre-2026-5070714"));
    CHECK(last.duration == 2100 && !strcmp(last_show, "Affaires sensibles"));      /* durée : celle de la grille */
    CHECK(rpapi_day_parse(day2, 1797940000, 1797960000, true, on_item, NULL, &r));
    CHECK(r.items == 2 && r.hidden == 3);       /* une page n'est acceptée que si c'est une adresse https sans rien d'étrange */
    static const char show2[] =
        "{\"data\":{\"diffusionsOfShowByUrl\":{\"edges\":["
        "{\"cursor\":\"MQ==\",\"node\":{\"title\":\"L'intégrale\",\"url\":\"https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles/a-1\","
        "\"published_date\":\"1798034680\",\"podcastEpisode\":null}},"
        "{\"cursor\":\"Mg==\",\"node\":{\"title\":\"Congo 1905\",\"url\":null,\"published_date\":\"1797602680\","
        "\"podcastEpisode\":{\"url\":\"https://proxycast.radiofrance.fr/x.mp3?project=y\",\"duration\":3284}}},"
        "{\"cursor\":\"Mw==\",\"node\":{\"title\":\"rien\",\"url\":null,\"published_date\":\"1797500000\",\"podcastEpisode\":null}}]}}}";
    n_items = 0;
    CHECK(rpapi_show_parse(show2, false, on_item, NULL, &r) && r.items == 1 && r.hidden == 2 && n_items == 1);
    n_items = 0;
    CHECK(rpapi_show_parse(show2, true, on_item, NULL, &r) && r.items == 2 && r.hidden == 1 && n_items == 2);
    CHECK(rpapi_show_query(q, sizeof q, "https://x.fr/a-b", "") && strstr(q, "node { title url published_date podcastEpisode {"));

    /* --- adresse du fichier lue dans la page d'une diffusion ---
     * Extrait d'une vraie page (24/12/2026), précédé de ce qui pourrait tromper : le nom sans valeur,
     * une vidéo, une adresse démesurée. Donnée en morceaux de toutes les tailles. */
    {
        static char page[6000];
        const char *want = "https://media.radiofrance-podcast.net/podcast09/26774-22.12.2026-ITEMA_24803101-2026F22805S0356-NET_MFI_"
                           "8FB6F46D-FF7C-4247-BDA3-898B7C80E34C-27-7c67fe222c2fd9814bd0002cbd0c5126.m4a";
        int n = snprintf(page, sizeof page,
                         "<html><head><script>var a={\"contentUrl\"};x=\"\"contentUrl\"\";</script>"
                         "<script type=\"application/ld+json\">{\"@type\":\"VideoObject\",\"contentUrl\":\"https://www.youtube.com/watch?v=abc\"},"
                         "{\"contentUrl\":\"https://x.fr/%0*d.mp3\"},"
                         "{\"@type\":\"RadioEpisode\",\"name\":\"Le procès d'Oscar Wilde\",\"mainEntity\":{\"@type\":\"AudioObject\","
                         "\"contentUrl\":\"%s\",\"duration\":\"P0Y0M0DT0H54M19S\",\"encodingFormat\":\"audio/mp4\"}},"
                         "{\"contentUrl\":\"https://x.fr/apres.mp3\"}</script>", 600, 7, want);
        for (int piece = 1; piece <= n; piece += piece < 40 ? 1 : 97) {
            rpapi_scan_t sc;
            rpapi_media_t kind = RPAPI_MEDIA_NONE;
            rpapi_scan_init(&sc);
            for (int at = 0; at < n && kind == RPAPI_MEDIA_NONE; at += piece)
                kind = rpapi_scan(&sc, page + at, (size_t)(n - at < piece ? n - at : piece));
            CHECK(kind == RPAPI_MEDIA_M4A && !strcmp(sc.url, want));
        }
        /* écritures que le site pourrait adopter : espaces, barres et « & » échappés */
        static const struct { const char *html, *url; int kind; } v[] = {
            {"{\"contentUrl\" :\n \"https:\\/\\/a.fr\\/b.mp3?x=1\\u0026y=2\"}", "https://a.fr/b.mp3?x=1&y=2", RPAPI_MEDIA_MP3},
            {"\"contentUrl\":\"https://a.fr/b.M4A\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":\"https://a.fr/b.m4a?jeton=1#t\"", "https://a.fr/b.m4a?jeton=1#t", RPAPI_MEDIA_M4A},
            {"\"contentUrl\":\"http://a.fr/b.mp3\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":\"https://a.fr/b c.mp3\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":\"https://a.fr/\\u00e9.mp3\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":\"https://a.fr/\\u20ac.mp3\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":\"https://a.fr/b.mp3", "", RPAPI_MEDIA_NONE},              /* page coupée avant la fin de l'adresse */
            {"\"contenturl\":\"https://a.fr/b.mp3\"", "", RPAPI_MEDIA_NONE},
            {"\"contentUrl\":12,\"x\":\"https://a.fr/b.mp3\"", "", RPAPI_MEDIA_NONE},
        };
        for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
            rpapi_scan_t sc;
            rpapi_scan_init(&sc);
            rpapi_media_t kind = rpapi_scan(&sc, v[i].html, strlen(v[i].html));
            CHECK((int)kind == v[i].kind);
            CHECK(kind == RPAPI_MEDIA_NONE || !strcmp(sc.url, v[i].url));
        }
        CHECK(rpapi_media_kind("https://a.fr/x.mp3") == RPAPI_MEDIA_MP3 && rpapi_media_kind("https://a.fr/x.m4a") == RPAPI_MEDIA_M4A);
        CHECK(rpapi_media_kind("https://a.fr/x.mp4") == RPAPI_MEDIA_NONE);     /* une vidéo : pas pour le poste */
        CHECK(rpapi_media_kind("") == RPAPI_MEDIA_NONE && rpapi_media_kind(".mp3") == RPAPI_MEDIA_NONE);
    }

    n_items = 0;
    CHECK(rpapi_show_parse("{\"data\":{\"diffusionsOfShowByUrl\":{\"edges\":[{\"cursor\":\"MQ==\",\"node\":{\"title\":\"a\","
                           "\"published_date\":\"1797426240\",\"podcastEpisode\":{\"url\":\"u\",\"duration\":2754}}}]}}}",
                           false, on_item, NULL, &r));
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


    /* --- liste d'épisodes lue sur le site : données rangées à plat, chaque nom donne un rang --- */
    CHECK(rpapi_site_page("") == 1 && rpapi_site_page("#2") == 2 && rpapi_site_page("#181") == 181);
    CHECK(!rpapi_site_page("#1") && !rpapi_site_page("#0") && !rpapi_site_page("#-3") && !rpapi_site_page("#2x"));
    CHECK(!rpapi_site_page("MjA=") && !rpapi_site_page("#10000") && !rpapi_site_page("#") && !rpapi_site_page("# 2"));
    char su[RPAPI_SITE_URL];
    CHECK(rpapi_site_url(su, sizeof su, "https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles", 1));
    CHECK(!strcmp(su, "https://www.radiofrance.fr/franceinter/podcasts/affaires-sensibles/__data.json"));
    CHECK(rpapi_site_url(su, sizeof su, "https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles", 2));
    CHECK(!strcmp(su, "https://www.radiofrance.fr/franceinter/podcasts/affaires-sensibles/__data.json?p=2"));
    CHECK(rpapi_site_url(su, sizeof su, "https://www.radiofrance.fr/franceinfo/podcasts/le-tour-de-la-question/", 12));
    CHECK(!strcmp(su, "https://www.radiofrance.fr/franceinfo/podcasts/le-tour-de-la-question/__data.json?p=12"));
    CHECK(!rpapi_site_url(su, sizeof su, "http://www.franceinter.fr/franceinter/podcasts/a", 1));
    CHECK(!rpapi_site_url(su, sizeof su, "https://www.francebleu.fr/emissions/a", 1));
    CHECK(!rpapi_site_url(su, sizeof su, "https://www.franceinter.fr/franceinter/podcasts/a?x=1", 1));
    CHECK(!rpapi_site_url(su, sizeof su, "https://www.franceinter.fr/franceinter/podcasts/a b", 1));
    CHECK(!rpapi_site_url(su, sizeof su, "https://www.franceinter.fr", 1));
    CHECK(!rpapi_site_url(su, sizeof su, "https://www.franceinter.fr/franceinter/podcasts/a", 0));
    CHECK(!rpapi_site_url(su, 60, "https://www.franceinter.fr/franceinter/podcasts/affaires-sensibles", 1));
    /* six épisodes : A entier ; B sans page (la météo) ; C et D sans son ; E dont la page n'est pas
     * un chemin du site ; F entier, sans durée */
    static const char site[] =
        "{\"type\":\"data\",\"nodes\":[{\"type\":\"data\",\"data\":[{\"alert\":-1,\"station\":1},\"x\"]},null,"
        "{\"type\":\"data\",\"data\":["
        "{\"content\":1},{\"expressions\":2},{\"next\":3,\"prev\":-1,\"items\":4},\"MjA=\",[5,12,15,18,21,24],"
        "{\"startDate\":6,\"duration\":7,\"manifestation\":8,\"titleProps\":10},1797948260,3236,{\"duration\":9},3200,"
        "{\"href\":11,\"title\":27},\"/franceinter/podcasts/a/ep-1\","
        "{\"startDate\":6,\"manifestation\":8,\"titleProps\":13},{\"href\":14,\"title\":28},\"\","
        "{\"startDate\":6,\"manifestation\":16,\"titleProps\":10},null,0,"
        "{\"startDate\":6,\"manifestation\":-1,\"titleProps\":10},0,0,"
        "{\"startDate\":6,\"manifestation\":8,\"titleProps\":22},{\"href\":23,\"title\":27},\"https://ailleurs.example/x\","
        "{\"startDate\":29,\"manifestation\":25,\"titleProps\":26},{\"__typename\":28},{\"href\":30,\"title\":28},"
        "\" Titre\\u00a0A  - L'int\\u00e9grale \",\"Autre\",1797000000,\"/franceculture/podcasts/b/ep-2\"]}]}";
    n_items = 0;
    CHECK(rpapi_site_parse(site, 2, false, on_item, NULL, &r));
    CHECK(r.items == 2 && r.hidden == 4 && n_items == 2 && !strcmp(r.cursor, "#3"));
    CHECK(first.start == 1797948260 && first.duration == 3200 && !strcmp(first_title, "Titre A - L'intégrale"));
    CHECK(!strcmp(first_page, "https://www.radiofrance.fr/franceinter/podcasts/a/ep-1") && !first.url[0]);
    CHECK(last.start == 1797000000 && last.duration == 0 && !strcmp(last_title, "Autre"));
    CHECK(!strcmp(last_page, "https://www.radiofrance.fr/franceculture/podcasts/b/ep-2") && !last_url[0]);
    /* avec les épisodes qui ont un son mais pas de page (B), rendus sans adresse et toujours comptés
     * sans fichier : c'est par eux que le modem va chercher un MP3 dans l'Open API */
    n_items = 0;
    CHECK(rpapi_site_parse(site, 2, true, on_item, NULL, &r));
    CHECK(r.items == 2 && r.hidden == 4 && n_items == 4 && !strcmp(r.cursor, "#3"));
    CHECK(!strcmp(first_page, "https://www.radiofrance.fr/franceinter/podcasts/a/ep-1") && !strcmp(last_title, "Autre"));
    /* les deux sources réunies, épisode par épisode, par l'heure de diffusion (dans cet essai A, B
     * et E ont la même). Une page donnée par l'API ne remplace pas celle du site (A) mais sert à
     * qui n'en a pas (B), une seule fois (E reste sans rien) ; un MP3 donné par l'API passe devant
     * la page (F) ; une diffusion que seule l'API connaît (heure 5) n'entre pas dans la liste */
    static rpapi_row_t site_rows[RPAPI_ROWS], api_rows[RPAPI_ROWS];
    rpapi_rows_t sl = {.rows = site_rows}, al = {.rows = api_rows};
    CHECK(rpapi_site_parse(site, 1, true, rpapi_rows_add, &sl, &r) && sl.n == 4 && sl.mp3 == 0 && !sl.dropped);
    CHECK(!strcmp(site_rows[0].title, "Titre A - L'intégrale") && site_rows[0].page && !site_rows[1].url[0] && !site_rows[2].url[0]);
    rpapi_item_t a1 = {.start = 1797948260, .duration = 9, .show = "", .title = "A par l'API", .url = "", .page = "https://p/a", .show_url = ""};
    rpapi_item_t a2 = {.start = 1797000000, .duration = 77, .show = "", .title = "F", .url = "https://m/f.mp3", .page = "", .show_url = ""};
    rpapi_item_t a3 = {.start = 5, .duration = 1, .show = "", .title = "ailleurs", .url = "https://m/x.mp3", .page = "", .show_url = ""};
    rpapi_rows_add(&al, &a1);
    rpapi_rows_add(&al, &a2);
    rpapi_rows_add(&al, &a3);
    CHECK(al.n == 3 && al.mp3 == 2);
    CHECK(rpapi_rows_merge(&sl, NULL) == 2);
    CHECK(rpapi_rows_merge(&sl, &al) == 3 && sl.n == 4);
    CHECK(site_rows[0].page && !strcmp(site_rows[0].url, "https://www.radiofrance.fr/franceinter/podcasts/a/ep-1") && site_rows[0].duration == 3200);
    CHECK(site_rows[1].page && !strcmp(site_rows[1].url, "https://p/a") && !site_rows[2].url[0]);
    CHECK(!site_rows[3].page && !strcmp(site_rows[3].url, "https://m/f.mp3") && site_rows[3].duration == 77);
    /* un MP3 à l'heure de A : il passe devant sa page, la durée connue du site reste ; B garde la sienne */
    rpapi_item_t a4 = {.start = 1797948260, .duration = 0, .show = "", .title = "en MP3", .url = "https://m/b.mp3", .page = "", .show_url = ""};
    rpapi_rows_t bl = {.rows = api_rows};
    rpapi_rows_add(&bl, &a4);
    CHECK(rpapi_rows_merge(&sl, &bl) == 3 && !site_rows[0].page && !strcmp(site_rows[0].url, "https://m/b.mp3") && site_rows[0].duration == 3200);
    CHECK(site_rows[1].page && !strcmp(site_rows[1].url, "https://p/a") && !site_rows[2].url[0]);
    /* une heure inconnue (0) ne rapproche rien */
    static rpapi_row_t z_site[2] = {{.start = 0, .duration = 10, .title = "sans heure"}}, z_api[2] = {{.start = 0, .url = "https://m/z.mp3"}};
    rpapi_rows_t zs = {.rows = z_site, .n = 1}, za = {.rows = z_api, .n = 1, .mp3 = 1};
    CHECK(rpapi_rows_merge(&zs, &za) == 0 && !z_site[0].url[0]);

    /* --- laquelle des deux listes rendre, à la première page d'une émission --- */
    static rpapi_row_t ps[RPAPI_ROWS], pa[RPAPI_ROWS];
    rpapi_rows_t pl = {.rows = ps}, ql = {.rows = pa};
    rpapi_result_t rs = {0}, ra = {0}, rr;
#define FILL(list, count, first, with_url, is_page) do { \
        for (int i_ = 0; i_ < (count); i_++) { \
            rpapi_row_t *w_ = &(list).rows[(list).n++]; \
            memset(w_, 0, sizeof *w_); \
            w_->start = 1000000 + 86400 * ((first) + i_); \
            w_->duration = 600; \
            w_->page = (is_page); \
            if (with_url) \
                snprintf(w_->url, sizeof w_->url, "https://x/%d", (first) + i_); \
            (list).mp3 += (with_url) && !(is_page); \
        } } while (0)
#define RESET() do { pl.n = pl.mp3 = pl.dropped = ql.n = ql.mp3 = ql.dropped = 0; memset(&rs, 0, sizeof rs); memset(&ra, 0, sizeof ra); } while (0)
    /* Affaires sensibles : le site a ses 20 pages, l'API 19 dont un MP3 : la liste du site, suite « #2 » */
    RESET();
    FILL(pl, 20, 0, true, true);
    FILL(ql, 1, 3, true, false);
    FILL(ql, 18, 4, true, true);
    rs.items = 20; strcpy(rs.cursor, "#2"); ra.hidden = 1; strcpy(ra.cursor, "MjA=");
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &pl && rr.items == 20 && rr.hidden == 0 && !strcmp(rr.cursor, "#2"));
    CHECK(!ps[3].page && !strcmp(ps[3].url, "https://x/3") && ps[4].page);
    /* le journal de 7 h : aucune page sur le site, l'API donne 19 MP3 sur 20. La liste de l'API et
     * SA suite : avec « #2 », les pages suivantes, lues sur le site seul, seraient vides */
    RESET();
    FILL(pl, 20, 0, false, false);
    FILL(ql, 19, 1, true, false);
    rs.hidden = 20; strcpy(rs.cursor, "#2"); ra.hidden = 1; strcpy(ra.cursor, "MjA=");
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &ql && rr.items == 19 && rr.hidden == 1 && !strcmp(rr.cursor, "MjA="));
    /* le journal de 8 h : une page sur le site pour chacun, 19 MP3 par l'API : il reste sur l'API */
    RESET();
    FILL(pl, 20, 0, true, true);
    FILL(ql, 19, 1, true, false);
    rs.items = 20; strcpy(rs.cursor, "#2"); ra.hidden = 1; strcpy(ra.cursor, "MjA=");
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &ql && !strcmp(rr.cursor, "MjA="));
    /* une chronique dont le dernier épisode n'a pas encore sa page, mais un MP3 par l'API : la liste
     * du site, avec ce MP3 */
    RESET();
    FILL(pl, 1, 0, false, false);
    FILL(pl, 19, 1, true, true);
    FILL(ql, 1, 0, true, false);
    FILL(ql, 15, 1, true, true);
    rs.items = 19; rs.hidden = 1; strcpy(rs.cursor, "#2"); ra.hidden = 4; strcpy(ra.cursor, "MjA=");
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &pl && rr.items == 20 && rr.hidden == 0 && !strcmp(rr.cursor, "#2"));
    CHECK(!ps[0].page && !strcmp(ps[0].url, "https://x/0"));
    /* une émission dont un épisode sur trois n'a de fichier que par l'API : elle y reste */
    RESET();
    FILL(pl, 6, 0, false, false);
    FILL(pl, 14, 6, true, true);
    FILL(ql, 6, 0, true, false);
    FILL(ql, 14, 6, true, true);
    rs.items = 14; rs.hidden = 6; strcpy(rs.cursor, "#2"); strcpy(ra.cursor, "MjA=");
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &ql && rr.items == 20 && !strcmp(rr.cursor, "MjA="));
    /* une seule source : celle qui a répondu ; aucune : rien */
    RESET();
    FILL(pl, 5, 0, true, true);
    FILL(pl, 2, 5, false, false);
    rs.items = 5; rs.hidden = 3; strcpy(rs.cursor, "#3");
    CHECK(rpapi_rows_pick(&pl, &rs, NULL, &ra, &rr) == &pl && rr.items == 5 && rr.hidden == 3 && !strcmp(rr.cursor, "#3"));
    FILL(ql, 4, 0, true, true);
    ql.dropped = 2; ra.hidden = 1; strcpy(ra.cursor, "NA==");
    CHECK(rpapi_rows_pick(NULL, &rs, &ql, &ra, &rr) == &ql && rr.items == 4 && rr.hidden == 3 && !strcmp(rr.cursor, "NA=="));
    CHECK(rpapi_rows_pick(NULL, &rs, NULL, &ra, &rr) == NULL && !rr.items && !rr.cursor[0]);
    /* le site répond par une liste vide et l'API par rien d'écoutable : la liste du site, vide */
    RESET();
    CHECK(rpapi_rows_pick(&pl, &rs, &ql, &ra, &rr) == &pl && !rr.items && !rr.hidden);

    /* --- réponses faites pour nuire : crochets emboîtés (cJSON descendrait d'autant dans la pile),
     * milliers de valeurs minuscules, heures démesurées, liste d'épisodes sans fin --- */
    static char deep[20000];
    size_t dn = 0;
    dn += (size_t)snprintf(deep, sizeof deep, "{\"nodes\":[{\"data\":[");
    for (int i = 0; i < 40; i++)
        deep[dn++] = '[';
    for (int i = 0; i < 40; i++)
        deep[dn++] = ']';
    snprintf(deep + dn, sizeof deep - dn, "]}]}");
    n_items = 0;
    CHECK(!rpapi_site_parse(deep, 1, true, on_item, NULL, &r) && !rpapi_show_parse(deep, true, on_item, NULL, &r));
    CHECK(!rpapi_day_parse(deep, 0, 9, true, on_item, NULL, &r));
    /* les crochets à l'intérieur d'un texte ne comptent pas */
    CHECK(rpapi_day_parse("{\"data\":{\"grid\":[{\"start\":3,\"diffusion\":{\"title\":\"[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[ \\\" [[\","
                          "\"podcastEpisode\":{\"url\":\"u\"}}}]}}", 0, 9, false, on_item, NULL, &r) && r.items == 1);
    static char many[70000];
    dn = (size_t)snprintf(many, sizeof many, "{\"nodes\":[{\"data\":[");
    for (int i = 0; i < 20000; i++)
        dn += (size_t)snprintf(many + dn, sizeof many - dn, "0,");
    snprintf(many + dn, sizeof many - dn, "0]}]}");
    CHECK(!rpapi_site_parse(many, 1, true, on_item, NULL, &r));
    /* 5 000 fois le même épisode : cent lus, pas plus */
    static char loop[40000];
    dn = (size_t)snprintf(loop, sizeof loop, "{\"nodes\":[{\"data\":[{\"content\":1},{\"expressions\":2},{\"next\":4,\"items\":3},[");
    for (int i = 0; i < 5000; i++)
        dn += (size_t)snprintf(loop + dn, sizeof loop - dn, "5,");
    snprintf(loop + dn, sizeof loop - dn,
             "5],\"MjA=\",{\"startDate\":6,\"manifestation\":7,\"titleProps\":8},1e300,{\"duration\":-4e9},{\"href\":9,\"title\":10},"
             "\"/s/podcasts/e/x\",\"T\"]}]}");
    n_items = 0;
    CHECK(rpapi_site_parse(loop, 1, true, on_item, NULL, &r) && n_items == 100 && r.items == 100 && r.hidden == 0);
    CHECK(last.start == 0 && last.duration == 0);       /* heure et durée démesurées : inconnues */
    static rpapi_row_t big_rows[2] = {{.start = 4294967295, .duration = 172799, .url = "https://x/w"}, {.start = 4294967295, .duration = 9}};
    rpapi_rows_t big = {.rows = big_rows, .n = 2};
    CHECK(rpapi_rows_parts(&big) == 1);

    /* morceaux d'une émission présente en entier (l'intégrale de 1000 à 4200) : le récit et
     * l'invité, qui y tiennent, ne manquent pas ; ne comptent pas comme morceaux un épisode d'un
     * autre jour, un épisode qui déborde, un jumeau de même durée, un épisode sans durée */
    static rpapi_row_t day_rows[8] = {
        {.start = 1000, .duration = 3200, .page = true, .url = "https://www.radiofrance.fr/x", .title = "intégrale"},
        {.start = 1000, .duration = 1900, .title = "récit"},
        {.start = 3220, .duration = 1000, .title = "invité"},
        {.start = 90000, .duration = 600, .title = "autre jour"},
        {.start = 3000, .duration = 1500, .title = "déborde"},
        {.start = 1000, .duration = 3200, .title = "jumeau"},
        {.start = 2000, .duration = 0, .title = "sans durée"},
        {.start = 880, .duration = 3400, .title = "plus long que l'intégrale"},
    };
    rpapi_rows_t dl = {.rows = day_rows, .n = 8};
    CHECK(rpapi_rows_parts(&dl) == 2);
    day_rows[0].url[0] = 0;
    CHECK(rpapi_rows_parts(&dl) == 0);
    dl.n = 0;
    CHECK(rpapi_rows_parts(&dl) == 0);
    /* liste pleine, adresse trop longue : écartés et comptés */
    rpapi_rows_t full = {.rows = api_rows};
    for (int i = 0; i < RPAPI_ROWS + 3; i++)
        rpapi_rows_add(&full, &a2);
    char longue[RPAPI_SITE_URL + 8];
    memset(longue, 'a', sizeof longue - 1);
    longue[sizeof longue - 1] = 0;
    rpapi_item_t a5 = {.start = 1, .show = "", .title = "t", .url = longue, .page = "", .show_url = ""};
    rpapi_rows_t one = {.rows = site_rows};
    rpapi_rows_add(&one, &a5);
    CHECK(full.n == RPAPI_ROWS && full.dropped == 3 && one.n == 0 && one.dropped == 1);
    /* dernière page : pas de suite */
    static const char site_end[] =
        "{\"type\":\"data\",\"nodes\":[{\"type\":\"data\",\"data\":[{\"content\":1},{\"expressions\":2},{\"next\":-1,\"items\":3},[4],"
        "{\"startDate\":5,\"manifestation\":6,\"titleProps\":7},12,{\"duration\":5},{\"href\":8,\"title\":9},\"/s/podcasts/e/x\",\"T\"]}]}";
    n_items = 0;
    CHECK(rpapi_site_parse(site_end, 181, false, on_item, NULL, &r) && r.items == 1 && !r.hidden && !r.cursor[0] && last.duration == 12);
    /* au-delà de la dernière page, le site renvoie à la première ; réponses abîmées, rangs hors du tableau */
    n_items = 0;
    CHECK(!rpapi_site_parse("{\"type\":\"redirect\",\"location\":\"/franceinter/podcasts/a\"}", 999, false, on_item, NULL, &r));
    CHECK(!rpapi_site_parse("", 1, false, on_item, NULL, &r) && !rpapi_site_parse("{\"type\":\"data\",\"nodes\":[{\"data\":[{\"cont", 1, false, on_item, NULL, &r));
    CHECK(!rpapi_site_parse("{\"nodes\":[{\"data\":[]},{\"data\":[{\"content\":7}]},{\"data\":[{\"content\":1},{\"expressions\":0}]}]}", 1, false, on_item, NULL, &r));
    CHECK(!rpapi_site_parse("{\"nodes\":[{\"data\":[{\"content\":1},{\"expressions\":2},{\"items\":3},\"pas une liste\"]}]}", 1, false, on_item, NULL, &r));
    CHECK(!rpapi_site_parse("{\"nodes\":{\"data\":[{\"content\":0}]}}", 1, false, on_item, NULL, &r) && !n_items);
    CHECK(rpapi_site_parse("{\"nodes\":[{\"data\":[{\"content\":1},{\"expressions\":2},{\"next\":4,\"items\":3},[99,-1,\"x\",0,3],\"MjA=\"]}]}", 1, false, on_item, NULL, &r));
    CHECK(!n_items && !r.items && r.hidden == 5 && !strcmp(r.cursor, "#2"));
    CHECK(rpapi_site_parse("{\"nodes\":[{\"data\":[{\"content\":1},{\"expressions\":2},{\"next\":4,\"items\":3},[],\"MjA=\"]}]}", 1, false, on_item, NULL, &r));
    CHECK(!r.items && !r.hidden && !r.cursor[0]);

    printf(fails ? "API : %d échecs\n" : "API : tout passe\n", fails);
    return fails != 0;
}
