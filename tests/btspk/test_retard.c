/* Le retard du son vers l'enceinte doit tenir : le vrai btspk.c (conversion 48 → 44,1 kHz et son
 * régulateur) face à un module qui garde 4096 trames d'avance dans son anneau, comme sur le poste.
 *
 * test_btspk.c ne voyait pas ce défaut : son « ESP32 » consomme le son sans anneau. Sur le poste le
 * module prend d'un coup 93 ms d'avance au départ. Jusqu'à la radio 0.16, c'était pris sur l'avance de
 * la radio, et la correction, limitée à 20 ppm par seconde, oscillait ensuite sans fin entre ses
 * butées : le retard total allait de 5 à 390 ms en quelques minutes, l'enceinte manquait de son par
 * moments. Avec « poste et enceinte ensemble », un retard réglé à l'oreille ne tenait pas.
 *
 * Puis ce qui arrive en cours d'écoute : l'enceinte met le flux en pause, la liaison Bluetooth
 * s'encombre, la sortie audio de la radio s'arrête un instant, la liaison avec le module est prise
 * par un fichier, l'enceinte est perdue. Le retard doit revenir en une seconde ou deux, sans que du
 * vieux son soit joué.
 *
 *   make -C tests/btspk */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "btspk.h"

TickType_t test_ticks;
void (*test_tap)(const int16_t *, uint32_t);

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            fails++; \
            printf("    ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

typedef enum {
    EV_NONE,
    EV_SUSPEND,     /* l'enceinte met le flux en pause : le module ne joue plus, et vide son anneau à la reprise */
    EV_JAM,         /* liaison Bluetooth encombrée : le module ne peut plus rien envoyer, son anneau reste plein ;
                     * à la reprise il laisse tomber ce temps-là (ce que le vrai module ne fait pas : voir EV_CATCH) */
    EV_RADIO_GAP,   /* la sortie audio de la radio s'arrête (codec relancé) : plus rien n'arrive à la conversion */
    EV_LINK_BUSY,   /* la liaison radio–module porte autre chose (fichier) : la conversion n'est plus appelée */
    EV_LOSS,        /* enceinte perdue, puis revenue */
    EV_CATCH,       /* liaison Bluetooth encombrée, comme sur le poste (bt.c, tx_timer_cb) : le module doit à
                     * l'enceinte le temps du blocage, une demi-seconde au plus, et le lui envoie ensuite d'un
                     * trait, à une fois et demie la vitesse. Radio 0.20.0 : le son resté chez la radio pendant
                     * le blocage est ce qu'il vient chercher ; avant, elle le sautait, et le retard tombait
                     * de la durée du blocage pendant des dizaines de secondes. */
} ev_t;
static const char *const ev_name[] = {"", "flux en pause", "Bluetooth encombré (temps laissé)", "sortie audio arrêtée", "liaison prise",
                                      "enceinte perdue", "Bluetooth encombré puis rattrapé"};

static TickType_t clock_ms;     /* le temps continue d'un essai à l'autre, comme sur le poste */
#define STAMP 30000             /* le son porte son heure, modulo 30 s : on reconnaît du vieux son */
#define EV_AT (8 * 60000L)

/* `mod_ppm` : horloge du module par rapport à celle de la radio. Un événement de `ev_ms` à la 8e minute. */
static void run(double mod_ppm, int minutes, ev_t ev, long ev_ms)
{
    static int16_t blk[480 * 2], pkt[240 * 2];
    btspk_enable(true);
    double fill = 0, debt = 0;
    long last_ex = -100, total = (long)minutes * 60000, ev_end = EV_AT + ev_ms;
    /* Délai accordé pour retrouver le retard : deux secondes. Sauf quand la sortie audio de la radio
     * ne s'arrête qu'un instant (moins que ses 100 ms d'avance) : rien n'est à sec, rien ne repart, et
     * c'est la correction qui refait l'avance perdue, à sa butée (0,3 %), en moins d'une minute. */
    long back_ms = ev == EV_RADIO_GAP && ev_ms < 100 ? 60000 : 2000;
    /* (après un blocage rattrapé : deux secondes après la fin du rattrapage, qui dure lui-même un peu plus de
     * deux fois le temps dû, une demi-seconde au plus) */
    if (ev == EV_CATCH)
        back_ms += (ev_ms < 500 ? ev_ms : 500) * 20 / 9;
    bool playing = false;
    double lat_min = 1e9, lat_max = -1e9, ppm_min = 1e9, ppm_max = -1e9, fill_min = 1e9, dry_after = 0;
    double jump_max = 0, last_ppm = 0, old_max = 0, lat_min2 = 1e9, lat_max2 = -1e9, ppm_off_max = 0;
    for (long ms = 0; ms < total; ms++) {
        test_ticks = ++clock_ms;
        bool in_ev = ev != EV_NONE && ms >= EV_AT && ms < ev_end;
        if (ev == EV_LOSS && ms == EV_AT)
            btspk_enable(false);
        if (ev != EV_NONE && ms == ev_end) {
            if (ev == EV_LOSS) {
                btspk_enable(true);
                fill = 0;
                playing = false;
            }
            if (ev == EV_SUSPEND)
                fill = 0;       /* à la reprise du flux le module vide son anneau (bt.c, tx_start) */
        }
        /* sortie audio de la radio : un bloc de 480 trames toutes les 10 ms, qui porte son heure */
        if (ms % 10 == 0 && test_tap && !(in_ev && ev == EV_RADIO_GAP)) {
            int16_t v = (int16_t)(clock_ms % STAMP);
            for (int i = 0; i < 480 * 2; i++)
                blk[i] = v;
            test_tap(blk, 480);
        }
        if (in_ev && ev == EV_LOSS)
            continue;
        /* le module joue, sauf flux en pause ou Bluetooth encombré */
        if (playing && in_ev && ev == EV_CATCH) {
            debt += 44.1 * (1 + mod_ppm * 1e-6);
            if (debt > 22050)
                debt = 22050;
        }
        if (playing && !(in_ev && (ev == EV_SUSPEND || ev == EV_JAM || ev == EV_CATCH))) {
            double use = 44.1 * (1 + mod_ppm * 1e-6), more = debt < 0.45 * use ? debt : 0.45 * use;
            use += more;
            debt -= more;
            if (fill >= use) {
                fill -= use;
            } else {
                if (ms > ev_end + 1000 || (ev == EV_NONE && ms > 60000) || (ms > 60000 && ms < EV_AT))
                    dry_after += use - fill;
                fill = 0;
            }
        }
        /* la liaison (btlink.c) : un échange quand un paquet plein est dû, ou toutes les 6 ms ; la
         * conversion est appelée à chaque échange, même quand le module ne demande rien */
        double need = BTSPK_PEER_AHEAD - fill;
        if (need < 0)
            need = 0;
        if (!(in_ev && ev == EV_LINK_BUSY) && ms - last_ex >= 3 && (need >= 240 || ms - last_ex >= 6)) {
            btspk_peer_need((uint32_t)need);
            uint32_t n = btspk_produce(pkt, need > 240 ? 240 : (uint32_t)need);
            fill += n;
            if (n)
                playing = true;
            last_ex = ms;
            /* âge du son converti : jamais du vieux son (hors du tour de l'horodatage) */
            for (uint32_t i = 0; i < n; i += 60) {
                int v = pkt[2 * i], t = (int)(clock_ms % STAMP);
                if (v > 400 && v < STAMP - 400 && t > 400 && t < STAMP - 400) {
                    double age = fmod(t - v + STAMP, STAMP);
                    if (age > old_max)
                        old_max = age;
                }
            }
        }
        btspk_stats_t t;
        btspk_stats(&t);
        double lat = t.level / 48.0 + fill / 44.1;      /* ms entre la sortie audio de la radio et l'enceinte */
        bool calm = ms > 3 * 60000 && (ev == EV_NONE || ms < EV_AT);
        if (calm) {
            if (lat < lat_min) lat_min = lat;
            if (lat > lat_max) lat_max = lat;
            if (t.ppm < ppm_min) ppm_min = t.ppm;
            if (t.ppm > ppm_max) ppm_max = t.ppm;
            if (fill < fill_min) fill_min = fill;
            if (ms % 1000 == 0 && fabs(t.ppm - last_ppm) > jump_max)
                jump_max = fabs(t.ppm - last_ppm);
        }
        if (ev != EV_NONE && ms > ev_end + back_ms) {
            if (lat < lat_min2) lat_min2 = lat;
            if (lat > lat_max2) lat_max2 = lat;
            if (fabs(t.ppm + mod_ppm) > ppm_off_max)
                ppm_off_max = fabs(t.ppm + mod_ppm);
        }
        if (ms % 1000 == 0)
            last_ppm = t.ppm;
    }
    btspk_enable(false);
    if (ev == EV_NONE) {
        printf("  module %+5.0f ppm : retard de %5.1f à %5.1f ms, correction de %+5.0f à %+5.0f ppm (au plus %2.0f ppm d'une "
               "seconde à l'autre), module au plus bas %4.0f trames\n",
               mod_ppm, lat_min, lat_max, ppm_min, ppm_max, jump_max, fill_min);
    } else {
        printf("  module %+5.0f ppm, %s %ld ms : %.1f s après, retard de %5.1f à %5.1f ms, correction à %3.0f ppm près ; son le "
               "plus vieux %3.0f ms\n",
               mod_ppm, ev_name[ev], ev_ms, back_ms / 1000.0, lat_min2, lat_max2, ppm_off_max, old_max);
    }
    /* Le retard tient : 100 ms chez la radio et 93 chez le module, à la dent de scie près des blocs de
     * 10 ms. C'est ce que l'utilisateur règle à l'oreille dans « Poste et enceinte ». */
    CHECK(lat_min > 183 && lat_max < 201 && lat_max - lat_min < 14);
    /* la correction a rejoint l'écart d'horloge et n'en bouge plus ; la hauteur du son ne saute pas */
    CHECK(ppm_min > -mod_ppm - 60 && ppm_max < -mod_ppm + 60);
    CHECK(jump_max < 40);
    /* l'enceinte a toujours son avance, et jamais de silence une fois partie */
    CHECK(fill_min > 3500 && dry_after == 0);
    /* le son converti vient de la radio à l'instant : son avance, jamais plus. Sauf après un blocage de la
     * liaison Bluetooth : le son resté chez la radio pendant ce temps part quand le module vient le chercher
     * (EV_CATCH : il le joue à l'heure, l'enceinte l'attendait), ou pendant les 200 ms où la radio regarde
     * s'il le prend (EV_JAM). Une demi-seconde au plus : au-delà il est jeté. */
    CHECK(old_max < 260 + (ev == EV_CATCH || ev == EV_JAM ? (ev_ms < 550 ? ev_ms : 550) : 0));
    if (ev != EV_NONE) {
        /* après un événement : le retard est revenu, et la correction n'est pas partie en butée (un
         * écart de quelques millisecondes lui fait donner quelques centaines de ppm un instant : 0,05 %) */
        /* (blocage rattrapé de plus d'une demi-seconde : la radio n'a gardé que la demi-seconde que le module
         * peut devoir, comptée à un bloc de 10 ms près ; ces 5 ms au plus sont reprises par la correction en
         * une minute, à moins de 0,1 % de la hauteur du son) */
        bool long_catch = ev == EV_CATCH && ev_ms > 550;
        CHECK(lat_min2 > (long_catch ? 178 : 183) && lat_max2 < 201);
        CHECK(ppm_off_max < (long_catch ? 900 : 600));
    }
}

int main(void)
{
    printf("retard du son vers l'enceinte, module avec 4096 trames d'avance\n");
    static const double ppm[] = {0, 300, -300, 940, -940, 1500, -1500, 2500};
    for (unsigned i = 0; i < sizeof ppm / sizeof ppm[0]; i++)
        run(ppm[i], 12, EV_NONE, 0);
    static const struct { ev_t ev; long ms; } evs[] = {
        {EV_SUSPEND, 30}, {EV_SUSPEND, 100}, {EV_SUSPEND, 180}, {EV_SUSPEND, 400}, {EV_SUSPEND, 3000}, {EV_SUSPEND, 60000},
        {EV_JAM, 150}, {EV_JAM, 400}, {EV_JAM, 2000},
        {EV_CATCH, 80}, {EV_CATCH, 150}, {EV_CATCH, 400}, {EV_CATCH, 2000},
        {EV_RADIO_GAP, 60}, {EV_RADIO_GAP, 250}, {EV_RADIO_GAP, 2000},
        {EV_LINK_BUSY, 300}, {EV_LINK_BUSY, 20000},
        {EV_LOSS, 5000},
    };
    for (unsigned i = 0; i < sizeof evs / sizeof evs[0]; i++) {
        run(940, 11, evs[i].ev, evs[i].ms);
        if (i % 3 == 0)
            run(-1500, 11, evs[i].ev, evs[i].ms);
    }
    printf("retard vers l'enceinte : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
