/* Commande de l'ampli (firmware/App/audio/amp.c) : la séquence demandée par le shield, pas à pas.
 * Deux règles sont contrôlées à chaque instant : le son ne passe jamais vers un ampli éteint ou en
 * train de démarrer, et le 12 V n'est jamais coupé pendant que le son passe. */
#include <stdio.h>

#include "amp.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static bool en, open_;
static uint32_t now, en_since, switches;

static void enable(bool on)
{
    if (on != en) {
        switches++;
        CHECK(!(open_ && !on));                 /* jamais coupé pendant que le son passe */
        if (on)
            en_since = now;
    }
    en = on;
}
static void gate(bool o)
{
    if (o)
        CHECK(en && now - en_since >= AMP_START_MS);   /* le son n'arrive qu'à un ampli démarré */
    open_ = o;
}

/* Avance de `ms`, un pas toutes les 50 ms comme la boucle principale */
static void run(uint32_t ms, bool want)
{
    for (uint32_t t = 0; t < ms; t += 50) {
        now += 50;
        amp_poll(now, want);
    }
}

int main(void)
{
    now = 5000;
    amp_init(enable, gate);
    CHECK(!en && !open_ && amp_state() == AMP_OFF);

    /* en veille : rien */
    run(10000, false);
    CHECK(!en && !open_ && switches == 0);

    /* la radio s'allume : 12 V tout de suite, son 0,3 s plus tard */
    run(50, true);
    CHECK(en && !open_ && amp_state() == AMP_STARTING);
    run(200, true);
    CHECK(en && !open_);
    run(100, true);
    CHECK(en && open_ && amp_state() == AMP_ON);
    run(60000, true);
    CHECK(en && open_);

    /* retour en veille : l'ampli tient 3 s, le son est coupé, puis le 12 V */
    run(2900, false);
    CHECK(en && open_);
    run(150, false);
    CHECK(en && !open_ && amp_state() == AMP_STOPPING);
    run(200, false);
    CHECK(!en && !open_ && amp_state() == AMP_OFF);

    /* aller-retour rapide veille / radio : pas de coupure */
    run(1000, true);
    uint32_t n = switches;
    for (int i = 0; i < 5; i++) {
        run(1500, false);
        run(1500, true);
    }
    CHECK(switches == n && en && open_);

    /* radio rallumée pendant le fondu de sortie : le son revient sans attendre, 12 V jamais coupé */
    run(AMP_LINGER_MS + 50, false);
    CHECK(amp_state() == AMP_STOPPING && en);
    run(50, true);
    CHECK(amp_state() == AMP_ON && open_ && switches == n);

    /* avant le mode Stop : coupure immédiate */
    amp_off_now();
    CHECK(!en && !open_ && amp_state() == AMP_OFF);

    /* besoin très bref (radio allumée puis éteinte aussitôt) : le démarrage va au bout, puis s'éteint */
    run(50, true);
    run(100, false);
    CHECK(en && !open_);
    run(300, false);
    CHECK(en && open_);
    run(AMP_LINGER_MS + AMP_FADE_MS + 100, false);
    CHECK(!en && !open_);

    /* son des touches, poste en veille : la première touche réveille l'ampli pour 4 s */
    amp_hold(now, 4000);
    run(350, false);
    CHECK(en && open_);
    amp_hold(now, 4000);            /* seconde touche : elle s'entend, et prolonge */
    run(3900, false);
    CHECK(en && open_);
    run(4000 + AMP_LINGER_MS, false);
    CHECK(!en && !open_);

    /* passage du compteur de temps par zéro */
    now = 0xFFFFFF00u;
    amp_off_now();
    run(1000, true);
    CHECK(en && open_);
    run(10000, false);
    CHECK(!en && !open_);

    printf(fails ? "%d échec(s) sur %d contrôles\n" : "ampli : tout passe (%d contrôles)\n", fails ? fails : checks, checks);
    return fails != 0;
}
