/* Choix de la vitesse du processeur (firmware/App/power/cpugov.c) : fenêtre après fenêtre, comme le
 * fait la carte toutes les 250 ms. */
#include <stdio.h>

#include "cpugov.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static cpugov_t g;

/* `seconds` à la charge donnée, sans toucher l'écran ; retourne la vitesse à la fin */
static uint16_t run(double seconds, uint8_t load, cpugov_mode_t mode)
{
    uint16_t mhz = g.mhz;
    for (int i = 0; i < (int)(seconds * 1000 / CPUGOV_PERIOD_MS); i++)
        mhz = cpugov_step(&g, mode, load, false);
    return mhz;
}

int main(void)
{
    /* démarrage : 200 MHz, et on y reste tant que la charge est modérée */
    cpugov_init(&g);
    CHECK(g.mhz == CPUGOV_SLOW_MHZ);
    CHECK(run(3600, 50, CPUGOV_AUTO) == 200);
    CHECK(run(60, CPUGOV_LOAD_HIGH - 1, CPUGOV_AUTO) == 200);
    CHECK(g.boosts == 0);

    /* une seule fenêtre chargée ne suffit pas, deux de suite oui */
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 80, false) == 200);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 40, false) == 200);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 80, false) == 200);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 80, false) == 400);
    CHECK(g.boosts == 1);

    /* à 400 MHz : la première fenêtre, à cheval sur le changement, ne compte pas ; il faut une
     * minute entière de calme pour ralentir, et une fenêtre chargée remet le compte à zéro */
    CHECK(run(CPUGOV_HOLD_S - 1, 20, CPUGOV_AUTO) == 400);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 60, false) == 400);
    CHECK(run(CPUGOV_HOLD_S - 1, 20, CPUGOV_AUTO) == 400);
    CHECK(run(2, 20, CPUGOV_AUTO) == 200);

    /* saturation : une seule fenêtre suffit */
    CHECK(run(1, 20, CPUGOV_AUTO) == 200);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 100, false) == 400);
    CHECK(g.boosts == 2);
    /* une charge qui, à 400 MHz, ne redescend pas sous le seuil de calme : il y reste */
    CHECK(run(7200, CPUGOV_LOAD_CALM + 1, CPUGOV_AUTO) == 400);

    /* charge par à-coups, une fenêtre chargée toutes les 20 s (image du diaporama) : pas d'oscillation */
    cpugov_init(&g);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 95, false) == 400);
    for (int k = 0; k < 100; k++) {
        CHECK(run(20, 15, CPUGOV_AUTO) == 400);
        CHECK(cpugov_step(&g, CPUGOV_AUTO, 55, false) == 400);
    }
    CHECK(g.boosts == 1);

    /* toucher l'écran : pleine vitesse aussitôt, sans compter comme une surcharge ; une minute après
     * le dernier toucher, retour à 200 MHz */
    cpugov_init(&g);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 5, true) == 400);
    CHECK(g.boosts == 0);
    CHECK(run(30, 10, CPUGOV_AUTO) == 400);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 5, true) == 400);
    CHECK(run(CPUGOV_HOLD_S - 1, 10, CPUGOV_AUTO) == 400);
    CHECK(run(2, 10, CPUGOV_AUTO) == 200);

    /* vitesses imposées : immédiates, quelles que soient la charge et l'écran ; le retour au mode
     * automatique repart de la vitesse en cours */
    cpugov_init(&g);
    CHECK(run(10, 0, CPUGOV_FAST) == 400);
    CHECK(run(10, 100, CPUGOV_SLOW) == 200);
    CHECK(cpugov_step(&g, CPUGOV_SLOW, 100, true) == 200);
    CHECK(g.boosts == 0);
    CHECK(run(1, 10, CPUGOV_FAST) == 400);
    CHECK(run(CPUGOV_HOLD_S - 1, 10, CPUGOV_AUTO) == 400);
    CHECK(run(2, 10, CPUGOV_AUTO) == 200);

    /* recherche du bruit de fond : le toucher n'accélère pas, la charge si ; et le retour à 200 MHz
     * ne demande que deux secondes de calme */
    cpugov_init(&g);
    CHECK(run(1, 10, CPUGOV_AUTO) == 200);
    CHECK(cpugov_step(&g, CPUGOV_AUTO, 10, true) == 400);     /* le toucher qui a ouvert la fenêtre */
    CHECK(cpugov_step(&g, CPUGOV_QUIET, 10, true) == 400);    /* fenêtre à cheval sur le changement */
    CHECK(run(CPUGOV_HOLD_QUIET_S - 0.5, 10, CPUGOV_QUIET) == 400);
    CHECK(run(1, 10, CPUGOV_QUIET) == 200);
    for (int i = 0; i < 40; i++)
        CHECK(cpugov_step(&g, CPUGOV_QUIET, 20, true) == 200);  /* on touche, il reste à 200 MHz */
    CHECK(cpugov_step(&g, CPUGOV_QUIET, 95, true) == 400);    /* mais une charge qui sature l'accélère */
    CHECK(g.boosts == 1);
    CHECK(run(0.25, 20, CPUGOV_QUIET) == 400);
    CHECK(run(3, 20, CPUGOV_QUIET) == 200);
    CHECK(run(1, 20, CPUGOV_AUTO) == 200);                    /* fenêtre fermée : retour au choix normal */

    if (fails)
        printf("horloge : %d échec(s) sur %d contrôles\n", fails, checks);
    else
        printf("horloge : tout passe (%d contrôles)\n", checks);
    return fails != 0;
}
