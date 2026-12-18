/* Mise à l'essai d'une nouvelle version du modem (esp32/main/trial.c) : chaque déroulement
 * possible d'un démarrage à l'essai, seconde par seconde. */
#include <stdio.h>
#include <string.h>

#include "trial.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

/* Un démarrage : chaque observation devient vraie à l'instant donné (jamais si négatif).
 * Retourne le verdict et l'instant où il tombe. */
typedef struct { int link, mode, failed, off, client, link_lost; } script_t;
static trial_verdict_t run(script_t s, uint32_t *when, const char **why)
{
    trial_t t;
    trial_begin(&t, 1000);
    trial_verdict_t first = TRIAL_WAIT;
    *when = 0;
    for (uint32_t now = 0; now < 4000; now++) {
        trial_input_t in = {
            .link_up = s.link >= 0 && (int)now >= s.link && !(s.link_lost >= 0 && (int)now >= s.link_lost),
            .mode_on = s.mode >= 0 && (int)now >= s.mode,
            .mode_failed = s.failed >= 0 && (int)now >= s.failed,
            .off_asked = s.off >= 0 && (int)now >= s.off,
            .client_ok = s.client >= 0 && (int)now >= s.client,
        };
        trial_verdict_t v = trial_step(&t, 1000 + now, &in);
        if (first == TRIAL_WAIT && v != TRIAL_WAIT) {
            first = v;
            *when = now;
            *why = t.why;
        } else {
            CHECK(v == TRIAL_WAIT);    /* un seul verdict, rendu une seule fois */
        }
    }
    return first;
}

#define NEVER -1

int main(void)
{
    uint32_t at;
    const char *why = "";

    /* déroulement normal : liaison à 3 s, mode à 4 s, page rouverte à 40 s */
    CHECK(run((script_t){3, 4, NEVER, NEVER, 40, NEVER}, &at, &why) == TRIAL_CONFIRM && at == 40);
    /* le client arrive tard, mais dans les 20 minutes */
    CHECK(run((script_t){3, 4, NEVER, NEVER, 1150, NEVER}, &at, &why) == TRIAL_CONFIRM);

    /* la radio ne répond jamais */
    CHECK(run((script_t){NEVER, NEVER, NEVER, NEVER, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == TRIAL_LINK_S);
    CHECK(strstr(why, "liaison"));
    /* liaison, mais la radio n'est pas en mode mise à jour */
    CHECK(run((script_t){3, NEVER, NEVER, NEVER, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 3 + TRIAL_MODE_S);
    CHECK(run((script_t){3, NEVER, NEVER, 4, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 4);
    /* le Wi-Fi ou le serveur ne démarre pas : c'est le défaut qu'il ne faut surtout pas garder */
    CHECK(run((script_t){3, NEVER, 5, NEVER, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 5);
    CHECK(strstr(why, "ne démarre pas"));
    /* le mode démarre, mais personne ne peut rouvrir la page (Wi-Fi muet, clé refusée…) */
    CHECK(run((script_t){3, 4, NEVER, NEVER, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 4 + TRIAL_CLIENT_S);
    CHECK(strstr(why, "rouvert"));
    /* la fenêtre de la radio est fermée avant la preuve */
    CHECK(run((script_t){3, 4, NEVER, 30, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 30);
    /* le mode tombe en cours d'essai */
    CHECK(run((script_t){3, 4, 60, NEVER, NEVER, NEVER}, &at, &why) == TRIAL_REFUSE && at == 60);

    /* une requête servie sans liaison ne prouve rien : la version ne pourrait pas mettre la radio
     * à jour. Elle compte dès que la liaison est là. */
    CHECK(run((script_t){3, 4, NEVER, NEVER, 40, 20}, &at, &why) == TRIAL_REFUSE && at == 4 + TRIAL_CLIENT_S);
    /* la preuve et l'arrêt au même instant : la preuve l'emporte */
    CHECK(run((script_t){3, 4, NEVER, 50, 50, NEVER}, &at, &why) == TRIAL_CONFIRM && at == 50);
    /* une requête arrivée avant que le mode soit annoncé ne se perd pas */
    CHECK(run((script_t){3, 6, NEVER, NEVER, 5, NEVER}, &at, &why) == TRIAL_CONFIRM && at == 7);

    printf(fails ? "%d échec(s) sur %d contrôles\n" : "essai du modem : tout passe (%d contrôles)\n", fails ? fails : checks, checks);
    return fails != 0;
}
