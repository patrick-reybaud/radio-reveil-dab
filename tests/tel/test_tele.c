/* Télécommande, côté module : le vrai tele.c (état gardé, demandes à la radio, ordres de la page, JSON).
 * Ce que la radio envoie est ce que telctl.c envoie ; le JSON rendu est relu par un vrai lecteur
 * (verifier.py).   make -C tests/tel */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tele.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 30) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

static char json[TELE_JSON_MAX];
static const char *out_dir;
static int n_docs;

/* garde le JSON rendu, pour la relecture */
static size_t doc(uint32_t now, bool list)
{
    size_t n = tele_json(json, sizeof json, now, list);
    if (n && out_dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/tel_%03d.json", out_dir, n_docs++);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(json, 1, n, f);
            fclose(f);
        }
    }
    return n;
}

/* --- la radio, vue du module */
static char radio_e[48];                /* ce qu'elle répond à « TEL ? » ; vide : elle se tait (version d'avant la 0.18.0) */
static int n_w, n_full, n_list, n_other;

/* La page lit l'état, comme tel_get() de update.c : ce qui part vers la radio est compté, et la radio
 * répond à la demande de son état */
static void page_reads(uint32_t now, bool list)
{
    char m[48];
    for (int i = 0; i < 3 && tele_due(now, list, m, sizeof m); i++) {
        if (!strcmp(m, "TEL W"))
            n_w++;
        else if (!strcmp(m, "TEL LIST"))
            n_list++;
        else if (!strcmp(m, "TEL ?")) {
            n_full++;
            if (radio_e[0])
                tele_command(radio_e, now);
        } else
            n_other++;
    }
}

static void counts(void)
{
    n_w = n_full = n_list = n_other = 0;
}

static const char *const names[5] = {"FIP", "FRANCE CULTURE", "FRANCE INTER", "FRANCE MUSIQUE", "Une station \"citée\" \\ et après"};
static const unsigned sids[5] = {0xF224, 0xF202, 0xF201, 0xF203, 0x1234};
static const char *const keys[8] = {"D FRANCE INTER", "- ", "D FIP", "W Radio Meuh", "- ", "- ", "- ", "- "};

/* La radio envoie sa liste : huit présélections, `n` stations, la fin. `lost_k` (1 à 8) et `lost_s` (à
 * partir de 0) : un message perdu en route ; -1 : aucun. */
static void radio_list(uint32_t now, int n, int lost_k, int lost_s)
{
    char m[64];
    for (int k = 1; k <= 8; k++)
        if (k != lost_k) {
            snprintf(m, sizeof m, "TEL K %d %s", k, keys[k - 1]);
            tele_command(m, now);
        }
    for (int i = 0; i < n; i++)
        if (i != lost_s) {
            if (n <= 5)
                snprintf(m, sizeof m, "TEL S %d %X %s", i, sids[i], names[i]);
            else
                snprintf(m, sizeof m, "TEL S %d %X Station numéro %d", i, 0x1000 + i, i);
            tele_command(m, now);
        }
    snprintf(m, sizeof m, "TEL L %d", n);
    tele_command(m, now);
}

int main(int argc, char **argv)
{
    char msg[48];
    static char mem[TELE_MEMORY];
    out_dir = argc > 1 ? argv[1] : NULL;
    uint32_t now = 5000;

    /* --- Avant que le serveur soit là : les messages de la radio sont pris, sans effet ; rien n'est demandé */
    CHECK(tele_command("TEL E 1 30 90 D F201 5 A1B2", now) && !tele_command("SYNC ETAT 0 0 350 0 0 0", now) && !tele_command("TELE", now));
    CHECK(!tele_due(now, true, msg, sizeof msg));
    tele_init(mem, sizeof mem);

    /* --- La page s'ouvre face à une radio d'avant la 0.18.0 : elle ne répond pas, et écrirait chaque message
     * reçu dans son journal. Elle n'en reçoit presque pas : l'état demandé trois fois, puis une fois par minute,
     * et rien d'autre, même si la page veut la liste. */
    counts();
    for (uint32_t tt = 0; tt < 300000; tt += 500) {         /* cinq minutes de page ouverte */
        page_reads(now, true);
        now += 500;
    }
    CHECK(n_full == 7 && n_w == 0 && n_list == 0 && n_other == 0);
    printf("  radio qui ne répond pas, page ouverte cinq minutes : %d « TEL ? », %d autre(s) message(s)\n", n_full, n_w + n_list + n_other);
    CHECK(doc(now, false) && !strcmp(json, "{\"etat\":false}"));

    /* --- La radio répond : l'état arrive à la demande suivante ; tant qu'il n'est pas là, la page le sait */
    now += 60000;
    CHECK(tele_due(now, false, msg, sizeof msg) && !strcmp(msg, "TEL ?"));
    CHECK(!tele_due(now, false, msg, sizeof msg));
    CHECK(doc(now, false) && !strcmp(json, "{\"etat\":false}"));
    snprintf(radio_e, sizeof radio_e, "TEL E 1 30 90 D F201 5 A1B2");
    tele_command(radio_e, now + 40);
    tele_command("TEL N FRANCE INTER", now + 45);
    tele_command("TEL T Le 7/9.30 avec les invités de la", now + 50);
    tele_command("TEL U matinale et le journal", now + 55);
    now += 100;
    CHECK(doc(now, false) && strstr(json, "\"etat\":true") && strstr(json, "\"age\":60,") && strstr(json, "\"mode\":1,\"vol\":30,\"max\":90,\"n\":5,\"sig\":\"A1B2\""));
    CHECK(strstr(json, "\"sid\":\"F201\",\"src\":\"D\",\"nom\":\"FRANCE INTER\"") &&
          strstr(json, "\"texte\":\"Le 7/9.30 avec les invités de la matinale et le journal\"") && !strstr(json, "stations"));

    /* --- Elle reste ouverte : « je regarde encore » toutes les deux secondes, l'état entier toutes les dix */
    counts();
    for (uint32_t tt = 0; tt < 60000; tt += 500) {          /* la page lit toutes les demi-secondes pendant une minute */
        now += 500;
        page_reads(now, false);
    }
    CHECK(n_full >= 5 && n_full <= 7 && n_w >= 22 && n_w <= 26 && n_list == 0 && n_other == 0);
    printf("  page ouverte une minute : %d « TEL W », %d « TEL ? », rien d'autre\n", n_w, n_full);

    /* --- Ce que la radio pousse est pris tel quel ; un texte sans suite efface la suite d'avant */
    tele_command("TEL E 1 55 90 W 0 5 A1B2", now);
    tele_command("TEL N Radio Meuh", now);
    tele_command("TEL T Un titre", now);
    tele_command("TEL U ", now);
    CHECK(doc(now, false) && strstr(json, "\"vol\":55") && strstr(json, "\"sid\":\"0\",\"src\":\"W\",\"nom\":\"Radio Meuh\",\"texte\":\"Un titre\"}"));
    tele_command("TEL E 0 55 90 - 0 5 A1B2", now);
    tele_command("TEL N ", now);
    tele_command("TEL T ", now);
    CHECK(doc(now, false) && strstr(json, "\"mode\":0") && strstr(json, "\"nom\":\"\",\"texte\":\"\"}"));
    /* la radio ne dit plus rien : l'âge de l'état le dit à la page */
    CHECK(doc(now + 20000, false) && strstr(json, "\"age\":20000,"));
    /* l'état arrive pendant que la page lit : plus récent que l'heure de la lecture, il a l'âge zéro */
    CHECK(doc(now - 5, false) && strstr(json, "\"age\":0,"));
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 A1B2");

    /* --- La liste : demandée une fois quand la page la veut, rendue seulement entière */
    now += 20000;
    counts();
    page_reads(now, true);
    CHECK(n_list == 1);
    page_reads(now, true);
    now += 500;
    page_reads(now, true);
    CHECK(n_list == 1);                                     /* pas redemandée pendant qu'elle arrive */
    for (int k = 1; k <= 8; k++) {
        snprintf(msg, sizeof msg, "TEL K %d %s", k, keys[k - 1]);
        tele_command(msg, now);
    }
    for (int i = 0; i < 3; i++) {
        snprintf(msg, sizeof msg, "TEL S %d %X %s", i, sids[i], names[i]);
        tele_command(msg, now);
    }
    CHECK(doc(now, true) && !strstr(json, "stations"));     /* pas encore entière */
    for (int i = 3; i < 5; i++) {
        snprintf(msg, sizeof msg, "TEL S %d %X %s", i, sids[i], names[i]);
        tele_command(msg, now);
    }
    tele_command("TEL L 5", now);
    CHECK(doc(now, true) && strstr(json, "\"presets\":[{\"k\":\"D\",\"nom\":\"FRANCE INTER\"},{\"k\":\"-\",\"nom\":\"\"},{\"k\":\"D\",\"nom\":\"FIP\"},{\"k\":\"W\",\"nom\":\"Radio Meuh\"}"));
    CHECK(strstr(json, "\"stations\":[{\"sid\":\"F224\",\"nom\":\"FIP\"},{\"sid\":\"F202\",\"nom\":\"FRANCE CULTURE\"}") &&
          strstr(json, "{\"sid\":\"1234\",\"nom\":\"Une station \\\"citée\\\" \\\\ et après\"}]}"));
    CHECK(doc(now, false) && !strstr(json, "stations"));    /* la page ne la demande pas : état seul */
    for (int k = 0; k < 40; k++) {                          /* elle l'a : vingt secondes de lectures, pas redemandée */
        now += 500;
        page_reads(now, true);
    }
    CHECK(n_list == 1);

    /* --- Une station de la liste perdue en route : rien de faux n'est rendu, elle est redemandée */
    counts();
    radio_list(now, 5, -1, 1);
    CHECK(doc(now, true) && !strstr(json, "stations"));
    now += 500;
    page_reads(now, true);
    CHECK(n_list == 1);
    radio_list(now, 5, -1, -1);
    CHECK(doc(now, true) && strstr(json, "stations"));

    /* --- Une présélection perdue en route : la liste n'est pas « entière » pour autant. Sans cela la touche 3
     * garderait dans la page ce qu'elle était avant, sous la nouvelle signature, donc sans jamais être relue. */
    counts();
    tele_command("TEL E 1 55 90 D F201 5 0BAD", now);       /* la touche 3 vient de changer sur le poste */
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 0BAD");
    CHECK(doc(now, true) && !strstr(json, "stations"));
    now += 500;
    page_reads(now, true);
    CHECK(n_list == 1);
    radio_list(now, 5, 3, -1);                              /* « TEL K 3 » s'est perdu */
    CHECK(doc(now, true) && !strstr(json, "stations") && !strstr(json, "presets"));
    now += 500;
    page_reads(now, true);
    CHECK(n_list == 2);                                     /* redemandée aussitôt */
    radio_list(now, 5, 1, -1);                              /* cette fois c'est le premier qui manque */
    CHECK(doc(now, true) && !strstr(json, "presets"));
    now += 500;
    page_reads(now, true);
    CHECK(n_list == 3);
    radio_list(now, 5, -1, -1);
    CHECK(doc(now, true) && strstr(json, "{\"k\":\"D\",\"nom\":\"FIP\"}") && strstr(json, "stations") && strstr(json, "\"sig\":\"BAD\""));

    /* --- La radio recommence son envoi en route (la liste lui a été redemandée) : rien n'est doublé */
    for (int k = 1; k <= 8; k++) {
        snprintf(msg, sizeof msg, "TEL K %d %s", k, keys[k - 1]);
        tele_command(msg, now);
    }
    tele_command("TEL S 0 F224 FIP", now);
    tele_command("TEL S 1 F202 FRANCE CULTURE", now);
    radio_list(now, 5, -1, -1);
    CHECK(doc(now, true) && strstr(json, "\"stations\":[{\"sid\":\"F224\",\"nom\":\"FIP\"},{\"sid\":\"F202\",\"nom\":\"FRANCE CULTURE\"},{\"sid\":\"F201\""));

    /* --- Le nombre de stations change (une recherche vient de finir) : la liste gardée ne vaut plus */
    counts();
    tele_command("TEL E 1 55 90 D F201 37 0BAD", now);
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 37 0BAD");
    CHECK(doc(now, true) && !strstr(json, "stations") && strstr(json, "\"n\":37"));
    now += 100;
    page_reads(now, true);
    CHECK(n_list == 1);

    /* --- Une présélection a changé sur le poste : même nombre de stations, autre signature ; la liste gardée
     * ne vaut plus et se redemande. La même signature redite : la liste tient. */
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 A1B2");
    tele_command(radio_e, now);
    radio_list(now, 5, -1, -1);
    CHECK(doc(now, true) && strstr(json, "stations"));
    tele_command(radio_e, now);
    CHECK(doc(now, true) && strstr(json, "stations"));
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 C3D4");
    tele_command(radio_e, now);
    CHECK(doc(now, true) && !strstr(json, "stations") && strstr(json, "\"sig\":\"C3D4\""));
    counts();
    now += 100;
    page_reads(now, true);
    CHECK(n_list == 1);

    /* --- Plus de stations que la mémoire n'en tient : les premières sont rendues, rien ne déborde */
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 300 C3D4");
    tele_command(radio_e, now);
    radio_list(now, 300, -1, -1);
    CHECK(doc(now, true) && strstr(json, "Station numéro 159") && !strstr(json, "Station numéro 160"));

    /* --- Messages abîmés ou hors bornes : ignorés, rien ne déborde (vérifié par ASan) */
    {
        static const char *const bad[] = {"TEL E", "TEL E 1 2", "TEL E x y z", "TEL K 0 D x", "TEL K 9 D x", "TEL K 2", "TEL K 2 DD x", "TEL K 40 D x",
                                          "TEL S -1 F201 x", "TEL S 99999 F201 x", "TEL S 0 0 x", "TEL S 0 FFFFF x", "TEL S", "TEL L",
                                          "TEL N", "TEL T", "TEL U", "TEL X 1", "TEL ", ("TEL K 2 D " "0123456789012345678901234567890123456789012345678901234567890123456789")};
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(tele_command(bad[i], now));
        CHECK(doc(now, true) > 0);
    }
    /* texte de la radio qui n'est pas de l'UTF-8, guillemets, barres : le JSON reste lisible */
    tele_command("TEL N \xE9t\xE9 \"indien\" \\ \x01", now);
    tele_command("TEL T </script><script>alert(1)</script>", now);
    CHECK(doc(now, false) && !strchr(json, '\x01') && strstr(json, "\\\"indien\\\""));

    /* --- Module sans mémoire pour la liste : les présélections sont rendues, sans stations, et la liste
     * n'est pas redemandée sans fin */
    tele_init(NULL, 0);
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 E5F6");
    tele_command(radio_e, now);
    counts();
    now += 100;
    page_reads(now, true);
    CHECK(n_list == 1);
    radio_list(now, 5, -1, -1);
    CHECK(doc(now, true) && strstr(json, "\"presets\":[{\"k\":\"D\",\"nom\":\"FRANCE INTER\"}") && strstr(json, "\"stations\":[]}"));
    for (int k = 0; k < 60; k++) {
        now += 1000;
        page_reads(now, true);
    }
    CHECK(n_list == 1);
    tele_init(mem, sizeof mem);

    /* --- Tampon trop petit : rien de tronqué n'est rendu */
    CHECK(tele_json(json, 40, now, true) == 0 && tele_json(json, 0, now, false) == 0);

    /* --- Ordres de la page : une liste fermée, tout le reste est refusé */
    {
        static const struct { const char *body, *msg; } ok[] = {
            {"ON", "TEL ON"}, {"OFF", "TEL OFF"}, {"NEXT", "TEL NEXT"}, {"PREV", "TEL PREV"}, {"VOL 0", "TEL VOL 0"},
            {"VOL 100", "TEL VOL 100"}, {"P 1", "TEL P 1"}, {"P 8", "TEL P 8"}, {"SID F201", "TEL SID F201"}, {"SID f201", "TEL SID F201"},
            {"STOP", "TEL STOP"}, {"SNOOZE", "TEL SNOOZE"}, {"VOL+", "TEL VOL+"}, {"VOL-", "TEL VOL-"},
        };
        static const char *const bad[] = {"", "ON ", " ON", "on", "VOL", "VOL 101", "VOL -1", "VOL 5 5", "VOL 5\nTEL OFF", "P 0", "P 9", "SID 0",
                                          "SID 10000", "SID xyz", "LIST", "?", "W", "BT OFF", "STOP 1", "SNOOZE 5", "UPDATE ON 1234", "VOL 0x10", "P 1 ; OFF",
                                          "VOL+ ", "VOL++", "VOL +", "VOL+1", "VOL*"};
        for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++)
            CHECK(tele_order(ok[i].body, msg, sizeof msg) && !strcmp(msg, ok[i].msg));
        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            snprintf(msg, sizeof msg, "intact");
            CHECK(!tele_order(bad[i], msg, sizeof msg) && !strcmp(msg, "intact"));
        }
    }

    /* --- La radio se tait en cours de route (elle a planté, ou redémarre dans une version d'avant) : au bout
     * de deux demandes sans réponse le module cesse de lui parler, sauf une fois par minute ; elle revient,
     * et tout reprend à la lecture suivante */
    page_reads(now, false);
    radio_e[0] = 0;
    counts();
    for (uint32_t tt = 0; tt < 300000; tt += 500) {
        now += 500;
        page_reads(now, true);
    }
    CHECK(n_full >= 6 && n_full <= 8 && n_w <= 5 && n_list == 0 && n_other == 0);
    printf("  radio qui se tait, page ouverte cinq minutes : %d « TEL ? », %d « TEL W »\n", n_full, n_w);
    snprintf(radio_e, sizeof radio_e, "TEL E 1 55 90 D F201 5 E5F6");
    tele_command("TEL N FIP", now);                         /* elle dit quelque chose d'elle-même */
    counts();
    for (uint32_t tt = 0; tt < 20000; tt += 500) {
        now += 500;
        page_reads(now, false);
    }
    CHECK(n_full >= 2 && n_full <= 3 && n_w >= 6 && n_w <= 9);

    /* --- Des semaines de marche : le compteur de temps fait le tour, les demandes continuent */
    now = 0xFFFFF000u;
    page_reads(now, false);
    counts();
    for (int k = 0; k < 40; k++) {
        now += 500;
        page_reads(now, false);
    }
    CHECK(now < 0x10000 && n_w + n_full >= 9 && n_w + n_full <= 12);

    printf("télécommande, côté module : %d contrôles, %d échec(s), %d documents JSON à relire\n", checks, fails, n_docs);
    return fails != 0;
}
