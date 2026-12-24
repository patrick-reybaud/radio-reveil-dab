/* Radios en ligne, côté module (esp32/main/wradio.c) : demande à l'annuaire radio-browser.info,
 * lecture de sa réponse au fil de l'eau, reconnaissance du genre d'un flux, titres glissés dans le
 * flux.
 *
 *   test_wradio annuaire_essai.json essai.mp3 essai.aac essai_44.aac
 *        [--annuaire réponse.json trouvées écartées davantage]…  [--flux début.bin M|A|L|O|?]…
 *
 * annuaire_essai.json : quatorze descriptions de stations prises telles quelles dans de vraies
 * réponses de l'annuaire (24 décembre 2026), une par cas ; six ont été retouchées pour fabriquer
 * les cas rares (doublon, adresse non vérifiée, description démesurée, espaces, nom vide).
 * Les options servent à « make web » : de vraies réponses et de vrais débuts de flux, téléchargés
 * à l'instant, avec ce qu'un autre programme (Python) y a compté.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wradio.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

static uint8_t *load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("fichier absent : %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n + 1);
    *len = fread(b, 1, (size_t)n, f);
    b[*len] = 0;
    fclose(f);
    return b;
}

static uint32_t rnd_state = 12345;
static uint32_t rnd(void)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return rnd_state >> 8;
}

/* ------------------------------------------------ demande */

static void test_path(void)
{
    char p[WRADIO_PATH_MAX], small[40];
    CHECK(wradio_search_path(p, sizeof p, "fip", NULL));
    CHECK(!strcmp(p, "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=200&name=fip"));
    /* espaces autour retirés, signes réservés et accents en « %XX », octet par octet */
    CHECK(wradio_search_path(p, sizeof p, "  chérie fm & co ", "FR"));
    CHECK(strstr(p, "&name=ch%C3%A9rie%20fm%20%26%20co") && !strstr(p, "countrycode"));
    CHECK(wradio_search_path(p, sizeof p, "", "fr") && strstr(p, "&countrycode=FR") && !strstr(p, "name="));
    CHECK(wradio_search_path(p, sizeof p, NULL, "be") && strstr(p, "&countrycode=BE"));
    CHECK(!wradio_search_path(p, sizeof p, "", "") && !wradio_search_path(p, sizeof p, "   ", NULL));
    CHECK(!wradio_search_path(p, sizeof p, "", "FRA") && !wradio_search_path(p, sizeof p, "", "F1"));
    CHECK(!wradio_search_path(small, sizeof small, "fip", NULL));
    /* quarante-sept octets de mots, le plus long qu'envoie la radio, tout en accents */
    char words[48];
    for (int i = 0; i < 46; i += 2)
        memcpy(words + i, "é", 2);
    words[46] = 0;
    CHECK(wradio_search_path(p, sizeof p, words, NULL) && strlen(p) < WRADIO_PATH_MAX - 1);
}

/* ------------------------------------------------ réponse de l'annuaire */

typedef struct {
    int n;
    wradio_station_t st[WRADIO_FIND_MAX + 4];
} got_t;

static void on_station(void *ctx, const wradio_station_t *st)
{
    got_t *g = ctx;
    if (g->n < WRADIO_FIND_MAX + 4)
        g->st[g->n] = *st;
    g->n++;
}

/* Donne la réponse par morceaux de `step` octets (0 : de tailles au hasard) */
static void parse(const char *text, size_t len, size_t step, wradio_parse_t *p, got_t *g)
{
    memset(g, 0, sizeof *g);
    wradio_parse_init(p);
    for (size_t at = 0; at < len;) {
        size_t n = step ? step : 1 + rnd() % 700;
        if (n > len - at)
            n = len - at;
        if (!wradio_parse_feed(p, text + at, n, on_station, g))
            break;
        at += n;
    }
}

static void test_sample(const char *path)
{
    static wradio_parse_t p;
    static got_t g, ref;
    size_t len;
    char *text = (char *)load(path, &len);
    parse(text, len, len, &p, &ref);
    CHECK(!p.bad && p.closed && !p.more);
    CHECK(p.found == 7 && ref.n == 7);
    CHECK(p.unplayable == 5);       /* HLS, Ogg, codec inconnu, adresse de 200 caractères, description démesurée */
    CHECK(!strcmp(ref.st[0].name, "France Inter") && ref.st[0].codec == 'M' && ref.st[0].kbps == 128 &&
          !strcmp(ref.st[0].country, "FR") && !strncmp(ref.st[0].url, "http", 4));
    CHECK(!strcmp(ref.st[1].name, "France Info") && ref.st[1].codec == 'A' && ref.st[1].kbps == 192);
    CHECK(!strcmp(ref.st[2].name, "Nrj Hits") && ref.st[2].codec == 'A');        /* « AAC+ » : de l'AAC avec SBR */
    CHECK(!strcmp(ref.st[3].name, "RFI Monde"));                                 /* pictogramme retiré, écrit « \ud83d\udcfa » */
    CHECK(!strcmp(ref.st[4].name, "Chérie FM"));
    CHECK(!strcmp(ref.st[5].name, "FIP Jazz") && strstr(ref.st[5].url, "fipjazz"));      /* adresse d'origine, faute de mieux */
    CHECK(!strcmp(ref.st[6].name, "TSF Jazz"));                                  /* tabulation et espaces nettoyés */
    for (int i = 0; i < ref.n; i++) {
        char line[WRADIO_LINE_MAX];
        size_t n = wradio_line(line, sizeof line, &ref.st[i]);
        int tabs = 0;
        for (size_t k = 0; k < n; k++)
            tabs += line[k] == '\t';
        CHECK(n && line[n - 1] == '\n' && tabs == 5 && line[0] == 'W' && !strchr(ref.st[i].name, '\t'));
    }
    /* le même résultat quel que soit le découpage de la réponse */
    for (size_t step = 0; step <= 41; step++) {
        parse(text, len, step, &p, &g);
        CHECK(g.n == ref.n && p.unplayable == 5 && p.closed && !p.bad);
        CHECK(!memcmp(g.st, ref.st, (size_t)ref.n * sizeof g.st[0]));
    }
    /* réponse coupée en route : ce qui est entier est rendu, la liste n'est pas dite complète */
    parse(text, len / 2, 0, &p, &g);
    CHECK(!p.closed && !p.bad && g.n > 0 && g.n < ref.n);
    free(text);

    /* liste vide, et tout ce qui n'est pas une liste */
    parse("[]", 2, 1, &p, &g);
    CHECK(p.closed && !p.bad && g.n == 0 && p.unplayable == 0);
    parse(" \n[ ]\n", 6, 1, &p, &g);
    CHECK(p.closed && !p.bad);
    static const char *const wrong[] = {
        "{\"ok\":false,\"message\":\"erreur\"}", "<html><body>502 Bad Gateway</body></html>", "\"texte\"", "]", "[[1,2]]",
        "Service Unavailable",
    };
    for (unsigned i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        parse(wrong[i], strlen(wrong[i]), 1, &p, &g);
        CHECK(p.bad && g.n == 0);
    }
    /* une station sans adresse ni nom, des champs d'un genre inattendu : ni plantage ni station */
    static const char odd[] = "[{\"name\":12,\"url_resolved\":null,\"codec\":\"MP3\",\"hls\":0},"
                              "{\"name\":\"A\",\"url_resolved\":\"http://a.example/x\",\"codec\":\"mp3\",\"hls\":\"0\",\"bitrate\":-3,"
                              "\"extra\":{\"a\":[1,{\"b\":\"}]\"}]}},"
                              "{\"name\":\"B\\u00e9\\\"\\\\\",\"url_resolved\":\"ftp://b.example/x\",\"codec\":\"MP3\"},"
                              "{\"name\":\"C\",\"url_resolved\":\"http://c.example/a b\",\"codec\":\"MP3\"},"
                              "{\"name\":\"D\\ud83d\",\"url_resolved\":\"https://d.example/s\",\"codec\":\"AAC+\",\"countrycode\":\"be\"}]";
    parse(odd, sizeof odd - 1, 3, &p, &g);
    CHECK(p.closed && !p.bad && g.n == 2 && p.unplayable == 2);
    CHECK(!strcmp(g.st[0].name, "A") && g.st[0].kbps == 0 && g.st[0].codec == 'M');
    CHECK(!strcmp(g.st[1].name, "D\xEF\xBF\xBD") && !strcmp(g.st[1].country, "BE"));

    /* plus de stations que la radio n'en affiche : les soixante premières, et « il y en a d'autres » */
    static char big[64 * 1024];
    size_t n = 0;
    big[n++] = '[';
    for (int i = 0; i < 90; i++)
        n += (size_t)snprintf(big + n, sizeof big - n, "%s{\"name\":\"Station %d\",\"url_resolved\":\"http://s%d.example/flux\",\"codec\":\"%s\"}",
                              i ? "," : "", i, i, i % 10 == 9 ? "OGG" : "MP3");
    big[n++] = ']';
    parse(big, n, 0, &p, &g);
    CHECK(g.n == WRADIO_FIND_MAX && p.more && !p.bad && !strcmp(g.st[59].name, "Station 65") && p.unplayable == 6);
    /* un nom trop long est coupé entre deux caractères */
    n = (size_t)snprintf(big, sizeof big, "[{\"name\":\"");
    for (int i = 0; i < 70; i++)
        n += (size_t)snprintf(big + n, sizeof big - n, "é");
    n += (size_t)snprintf(big + n, sizeof big - n, "\",\"url_resolved\":\"http://x.example/\",\"codec\":\"MP3\"}]");
    parse(big, n, 0, &p, &g);
    CHECK(g.n == 1 && strlen(g.st[0].name) == 62 && (unsigned char)g.st[0].name[61] == 0xA9);
}

/* Vraie réponse, téléchargée à l'instant : les mêmes comptes qu'un autre programme */
static void test_real(const char *path, int found, int unplayable, int more)
{
    static wradio_parse_t p;
    static got_t g;
    size_t len;
    char *text = (char *)load(path, &len);
    parse(text, len, 0, &p, &g);
    printf("%s : %d stations, %d écartées%s (attendu %d, %d%s)\n", path, p.found, p.unplayable, p.more ? ", davantage" : "",
           found, unplayable, more ? ", davantage" : "");
    CHECK(!p.bad && (p.closed || p.more));
    CHECK(p.found == found && p.unplayable == unplayable && p.more == (more != 0));
    for (int i = 0; i < g.n && i < WRADIO_FIND_MAX; i++)
        CHECK(g.st[i].name[0] && g.st[i].url[0] && (g.st[i].codec == 'M' || g.st[i].codec == 'A'));
    free(text);
}

/* ------------------------------------------------ genre d'un flux */

static void test_kind(const char *mp3_path, const char *aac_path, const char *aac44_path)
{
    uint32_t rate = 1;
    size_t len;
    CHECK(wradio_kind_of_type("audio/mpeg") == WRADIO_MP3 && wradio_kind_of_type("audio/mpeg; charset=utf-8") == WRADIO_MP3);
    CHECK(wradio_kind_of_type("audio/aac") == WRADIO_AAC && wradio_kind_of_type("audio/aacp") == WRADIO_AAC &&
          wradio_kind_of_type("Audio/AACP") == WRADIO_AAC);
    CHECK(wradio_kind_of_type("application/vnd.apple.mpegurl") == WRADIO_LIST && wradio_kind_of_type("audio/x-mpegurl") == WRADIO_LIST &&
          wradio_kind_of_type("audio/x-scpls") == WRADIO_LIST);
    CHECK(wradio_kind_of_type("application/ogg") == WRADIO_OTHER && wradio_kind_of_type("text/html") == WRADIO_OTHER &&
          wradio_kind_of_type("audio/mp4") == WRADIO_OTHER && wradio_kind_of_type("video/MP2T") == WRADIO_OTHER);
    CHECK(wradio_kind_of_type("") == WRADIO_UNKNOWN && wradio_kind_of_type(NULL) == WRADIO_UNKNOWN &&
          wradio_kind_of_type("application/octet-stream") == WRADIO_UNKNOWN);

    uint8_t *mp3 = load(mp3_path, &len);
    CHECK(wradio_sniff(mp3, 2048, &rate) == WRADIO_MP3 && rate == 16000);
    /* un flux pris en route ne commence pas sur une trame */
    for (int off = 1; off < 2000; off += 37)
        CHECK(wradio_sniff(mp3 + 50000 + off, 2048, &rate) == WRADIO_MP3 && rate == 16000);
    CHECK(wradio_sniff(mp3, 300, &rate) == WRADIO_UNKNOWN && rate == 0);     /* moins de trois trames : rien de sûr */
    free(mp3);
    uint8_t *aac = load(aac_path, &len);
    uint32_t true_rate = (uint32_t)(len / 200);                              /* 200 s de son */
    CHECK(wradio_sniff(aac, 4096, &rate) == WRADIO_AAC && rate > true_rate * 3 / 4 && rate < true_rate * 5 / 4);
    for (int off = 1; off < 2000; off += 41)
        CHECK(wradio_sniff(aac + 70000 + off, 4096, &rate) == WRADIO_AAC && rate > true_rate / 2 && rate < true_rate * 2);
    free(aac);
    aac = load(aac44_path, &len);
    true_rate = (uint32_t)(len / 200);
    CHECK(wradio_sniff(aac + 1234, 4096, &rate) == WRADIO_AAC && rate > true_rate * 3 / 4 && rate < true_rate * 5 / 4);
    free(aac);

    static const char m3u[] = "#EXTM3U\n#EXT-X-VERSION:3\n#EXTINF:4.000,\n/a/b.ts\n";
    static const char pls[] = "[playlist]\nNumberOfEntries=1\nFile1=http://x.example/flux\n";
    static const char html[] = "\xEF\xBB\xBF \n<!DOCTYPE html><html>";
    static const uint8_t ogg[] = {'O', 'g', 'g', 'S', 0, 2, 0, 0, 0, 0, 0, 0, 0, 0};
    static const uint8_t mp4[] = {0, 0, 0, 0x1C, 'f', 't', 'y', 'p', 'i', 's', 'o', '5'};
    CHECK(wradio_sniff((const uint8_t *)m3u, sizeof m3u - 1, &rate) == WRADIO_LIST);
    CHECK(wradio_sniff((const uint8_t *)pls, sizeof pls - 1, &rate) == WRADIO_LIST);
    CHECK(wradio_sniff((const uint8_t *)html, sizeof html - 1, &rate) == WRADIO_OTHER);
    CHECK(wradio_sniff(ogg, sizeof ogg, &rate) == WRADIO_OTHER && wradio_sniff(mp4, sizeof mp4, &rate) == WRADIO_OTHER);
    /* du bruit, des 0xFF en série : jamais pris pour du son */
    static uint8_t noise[4096];
    for (int round = 0; round < 200; round++) {
        for (size_t i = 0; i < sizeof noise; i++)
            noise[i] = round % 2 ? (uint8_t)rnd() : (uint8_t)(rnd() % 3 ? 0xFF : rnd());
        CHECK(wradio_sniff(noise, sizeof noise, &rate) == WRADIO_UNKNOWN && rate == 0);
    }
    CHECK(wradio_sniff(noise, 0, &rate) == WRADIO_UNKNOWN && wradio_sniff(noise, 3, &rate) == WRADIO_UNKNOWN);
}

static void test_real_stream(const char *path, char want)
{
    size_t len;
    uint32_t rate = 0;
    uint8_t *b = load(path, &len);
    wradio_kind_t k = wradio_sniff(b, len < 4096 ? len : 4096, &rate);
    char got = k == WRADIO_MP3 ? 'M' : k == WRADIO_AAC ? 'A' : k == WRADIO_LIST ? 'L' : k == WRADIO_OTHER ? 'O' : '?';
    printf("%s : %c, %u octets/s (attendu %c)\n", path, got, (unsigned)rate, want);
    CHECK(got == want);
    CHECK((got != 'M' && got != 'A') || rate >= 1000);
    free(b);
}

/* ------------------------------------------------ titres glissés dans le flux */

static void test_icy(const char *mp3_path)
{
    static const struct { const char *raw, *want; } titles[] = {
        {"StreamTitle='Miles Davis - So What';", "Miles Davis - So What"},
        {"", NULL},                                                      /* bloc vide : rien de nouveau */
        {"StreamTitle='L'\xE9t\xE9 indien - Joe Dassin';StreamUrl='http://x.example/a?b=1';", "L'été indien - Joe Dassin"},   /* Latin-1 */
        {"StreamTitle='Barbara - Dis, quand reviendras-tu ?';StreamUrl='';", "Barbara - Dis, quand reviendras-tu ?"},
        {"StreamTitle='Bj\xC3\xB6rk \xE2\x80\x94  J\xC3\xB3ga\t';", "Björk — Jóga"},      /* UTF-8, espaces à nettoyer */
        {"StreamTitle='';", ""},
        {"StreamUrl='http://x.example/';", NULL},                        /* pas de titre : l'ancien reste */
        {"StreamTitle='It's 5 o'clock; somewhere';", "It's 5 o'clock; somewhere"},
    };
    const int n_titles = (int)(sizeof titles / sizeof titles[0]);
    size_t len;
    uint8_t *mp3 = load(mp3_path, &len);
    if (len > 600000)
        len = 600000;
    for (int round = 0; round < 6; round++) {
        const uint32_t metaint = round == 0 ? 8192 : round == 1 ? 16000 : 256 + rnd() % 40000;
        /* le flux tel que l'envoie le serveur */
        uint8_t *mux = malloc(len + (len / metaint + 2) * 4081);
        size_t m = 0, blocks = 0;
        for (size_t at = 0; at < len; at += metaint) {
            size_t k = len - at < metaint ? len - at : metaint;
            memcpy(mux + m, mp3 + at, k);
            m += k;
            if (k < metaint)
                break;
            const char *t = titles[blocks % (size_t)n_titles].raw;
            /* un titre démesuré une fois : il est coupé, le son n'en souffre pas */
            size_t tl = strlen(t), units = blocks == 11 ? 255 : (tl + 15) / 16;
            mux[m++] = (uint8_t)units;
            memset(mux + m, 0, units * 16);
            if (blocks == 11) {
                memset(mux + m, 'x', units * 16);
                memcpy(mux + m, "StreamTitle='", 13);
            } else {
                memcpy(mux + m, t, tl);
            }
            m += units * 16;
            blocks++;
        }
        static wradio_icy_t icy;
        wradio_icy_init(&icy, metaint);
        uint8_t *out = malloc(len + 16), chunk[1500];
        size_t o = 0, seen = 0, changes = 0;
        char last[WRADIO_TITLE_MAX] = "";
        for (size_t at = 0; at < m;) {
            size_t k = 1 + rnd() % (round == 5 ? 3 : sizeof chunk);
            if (k > m - at)
                k = m - at;
            memcpy(chunk, mux + at, k);
            size_t a = wradio_icy_feed(&icy, chunk, k);
            CHECK(a <= k);
            memcpy(out + o, chunk, a);
            o += a;
            at += k;
            if (icy.changed) {
                icy.changed = false;
                changes++;
                CHECK(strcmp(icy.title, last));
                snprintf(last, sizeof last, "%s", icy.title);
                /* c'est bien l'un des titres attendus, dans l'ordre */
                while (seen < blocks && !(titles[seen % (size_t)n_titles].want && seen != 11 &&
                                          !strcmp(titles[seen % (size_t)n_titles].want, icy.title)))
                    seen++;
                CHECK(seen < blocks || !strncmp(icy.title, "xxxx", 4) || icy.title[0] == 0);
            }
        }
        CHECK(o == len && !memcmp(out, mp3, len));          /* le son ressort octet pour octet */
        CHECK(blocks < 3 || changes >= 2);
        free(mux);
        free(out);
    }
    /* pas d'intervalle annoncé, ou un intervalle absurde : le flux passe tel quel */
    static wradio_icy_t none;
    uint8_t probe[64];
    memset(probe, 7, sizeof probe);
    wradio_icy_init(&none, 0);
    CHECK(wradio_icy_feed(&none, probe, sizeof probe) == sizeof probe);
    wradio_icy_init(&none, 3);
    CHECK(none.metaint == 0 && wradio_icy_feed(&none, probe, sizeof probe) == sizeof probe);
    wradio_icy_init(&none, 0x7FFFFFFF);
    CHECK(none.metaint == 0);
    free(mp3);
}

int main(int argc, char **argv)
{
    if (argc < 5) {
        printf("usage : test_wradio annuaire_essai.json essai.mp3 essai.aac essai_44.aac [--annuaire f n e d]… [--flux f g]…\n");
        return 2;
    }
    test_path();
    test_sample(argv[1]);
    test_kind(argv[2], argv[3], argv[4]);
    test_icy(argv[2]);
    for (int i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--annuaire") && i + 4 < argc) {
            test_real(argv[i + 1], atoi(argv[i + 2]), atoi(argv[i + 3]), atoi(argv[i + 4]));
            i += 4;
        } else if (!strcmp(argv[i], "--flux") && i + 2 < argc) {
            test_real_stream(argv[i + 1], argv[i + 2][0]);
            i += 2;
        }
    }
    printf("radios en ligne, module : %d échec(s)\n", fails);
    return fails != 0;
}
