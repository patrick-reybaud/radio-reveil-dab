/* Fiche d'une version publiée (esp32/main/majfiche.c), avec le vrai mbedTLS d'ESP-IDF et une fiche
 * signée par OpenSSL, comme le fait scripts/publier_maj.py. Aucun octet de la fiche ne doit pouvoir
 * changer sans qu'elle soit refusée.
 *
 *   test_fiche <fiche signée> <clé publique> <une autre clé publique> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "majfiche.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static char *load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    static char buf[4][8192];
    static int n;
    char *b = buf[n++];
    if (!f)
        exit(2);
    *len = fread(b, 1, 8191, f);
    b[*len] = 0;
    fclose(f);
    return b;
}

static bool good(const char *t, size_t n, const char *pem, size_t pem_len)
{
    maj_fiche_t f;
    return maj_fiche_read(t, n, &f) && maj_fiche_signed(t, &f, (const unsigned char *)pem, pem_len + 1);
}

int main(int argc, char **argv)
{
    size_t n, k, k2;
    if (argc != 4)
        return 2;
    const char *t = load(argv[1], &n), *key = load(argv[2], &k), *other = load(argv[3], &k2);
    maj_fiche_t f;

    CHECK(maj_fiche_read(t, n, &f));
    CHECK(!strcmp(f.tag, "v1.2.3") && !strcmp(f.radio.version, "1.2.3") && !strcmp(f.module.version, "1.1.0"));
    CHECK(f.radio.size == 1140248 && f.module.size == 1335808);
    CHECK(f.radio.sha256[0] == 0x11 && f.radio.sha256[31] == 0x11 && f.module.sha256[0] == 0xab);
    CHECK(!strcmp(f.note, "Réveils, écran et effets"));
    CHECK(good(t, n, key, k));
    CHECK(!good(t, n, other, k2));                 /* signée par quelqu'un d'autre */

    /* Tout octet changé, retiré ou coupé : refusée */
    char m[8192];
    int passed = 0;
    for (size_t i = 0; i < n; i++)
        for (int b = 0; b < 8; b++) {
            memcpy(m, t, n + 1);
            m[i] ^= (char)(1 << b);
            passed += good(m, n, key, k);
        }
    CHECK(passed == 0);
    passed = 0;
    for (size_t i = 0; i < n; i++)
        passed += good(t, i, key, k);
    CHECK(passed == 0);
    passed = 0;
    for (size_t i = 0; i < n; i++) {
        memcpy(m, t, i);
        memcpy(m + i, t + i + 1, n - i - 1);
        passed += good(m, n - 1, key, k);
    }
    CHECK(passed == 0);
    /* Quelque chose après la signature, ou une fiche dans la fiche */
    snprintf(m, sizeof m, "%sradio 9.9.9 1 %064d\n", t, 0);
    CHECK(!good(m, strlen(m), key, k));
    snprintf(m, sizeof m, "%s%s", t, t);
    CHECK(!good(m, strlen(m), key, k));
    memset(m, 'a', sizeof m);
    CHECK(!good(m, sizeof m, key, k));
    CHECK(!good("", 0, key, k));

    /* Champs mal formés, signature mise à part */
#define H "1111111111111111111111111111111111111111111111111111111111111111"
#define HEAD "RRMAJ1\ntag v1\n"
#define RADIO "radio 1.2.3 100 " H "\n"
#define MODULE "module 1.2.3 100 " H "\n"
    static const struct { const char *t; bool ok; } cases[] = {
        {HEAD RADIO MODULE "sig 3045\n", true},
        {HEAD RADIO MODULE "plus tard 12\nsig 3045\n", true},       /* ligne d'une version future : ignorée */
        {HEAD RADIO MODULE, false},
        {HEAD RADIO "sig 3045\n", false},
        {HEAD RADIO RADIO MODULE "sig 3045\n", false},
        {"RRMAJ2\ntag v1\n" RADIO MODULE "sig 3045\n", false},
        {"RRMAJ1\ntag ../../autre\n" RADIO MODULE "sig 3045\n", false},
        {"RRMAJ1\ntag v1 v2\n" RADIO MODULE "sig 3045\n", false},
        {HEAD "radio 1.2 100 " H "\n" MODULE "sig 3045\n", false},
        {HEAD "radio 1.2.3 0 " H "\n" MODULE "sig 3045\n", false},
        {HEAD "radio 1.2.3 99999999999 " H "\n" MODULE "sig 3045\n", false},
        {HEAD "radio 1.2.3 -5 " H "\n" MODULE "sig 3045\n", false},
        {HEAD "radio 1.2.3 100 " H "1\n" MODULE "sig 3045\n", false},
        {HEAD RADIO MODULE "sig 304\n", false},
        {HEAD RADIO MODULE "sig 30zz\n", false},
        {HEAD RADIO MODULE "sig 3045", false},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (checks++, maj_fiche_read(cases[i].t, strlen(cases[i].t), &f) != cases[i].ok) {
            fails++;
            printf("ÉCHEC : cas %u\n", i);
        }
    char big[600] = HEAD "note ";
    for (int i = 0; i < 100; i++)
        strcat(big, "é");
    strcat(big, "\n" RADIO MODULE "sig 3045\n");
    CHECK(maj_fiche_read(big, strlen(big), &f) && strlen(f.note) == 120);

    /* Versions */
    CHECK(maj_version("0.9.0") == 0x000900 && maj_version("10.2.255") == 0x0A02FF);
    CHECK(!maj_version("") && !maj_version("1.2") && !maj_version("1.2.3.4") && !maj_version("1.2.256") &&
          !maj_version("1..3") && !maj_version("v1.2.3") && !maj_version("1.2.3-rc1") && !maj_version("0.0.0"));
    CHECK(maj_version_newer("0.10.0", "0.9.9") && !maj_version_newer("0.9.0", "0.9.0") &&
          !maj_version_newer("0.8.9", "0.9.0") && !maj_version_newer("x", "0.9.0") && !maj_version_newer("1.0.0", ""));

    printf("fiche : %d contrôles, %d échecs\n", checks, fails);
    return fails != 0;
}
