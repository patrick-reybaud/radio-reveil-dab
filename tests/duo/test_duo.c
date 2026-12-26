/* Poste et enceinte ensemble : le vrai duo.c, bloc après bloc comme dans l'interruption de la
 * sortie audio. Ce qui sort du poste doit être ce qui est entré, retardé du nombre de trames
 * demandé, à l'échantillon près ; en stéréo chacun ne reçoit que sa voie ; un changement de réglage
 * ne claque pas.   make -C tests/duo */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "duo.h"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 20) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

#define CAP 65536u
#define BLOCK 480u
static int16_t ring[CAP * 2];
static duo_t d;

/* Source : chaque trame porte son numéro, voie gauche et voie droite distinctes */
static int16_t src_l(uint32_t k) { return (int16_t)(k * 7u + 3u); }
static int16_t src_r(uint32_t k) { return (int16_t)(k * 13u + 5000u); }
static uint32_t pos;            /* trames déjà jouées */

static void block(int16_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        out[2 * i] = src_l(pos + i);
        out[2 * i + 1] = src_r(pos + i);
    }
    duo_local(&d, out, n);
    pos += n;
}

static void start(void)
{
    duo_init(&d, ring, CAP);
    pos = 0;
}

/* Joue `blocks` blocs et vérifie, après le bloc du fondu, la sortie attendue pour le retard et la voie */
static void expect(uint32_t delay, int side, uint32_t n, int blocks)
{
    int16_t out[2 * 4096];
    for (int b = 0; b < blocks; b++) {
        uint32_t p0 = pos;
        block(out, n);
        if (b == 0)
            continue;           /* le premier bloc après un changement est un fondu */
        for (uint32_t i = 0; i < n; i++) {
            uint32_t k = p0 + i;
            int16_t l = k >= delay ? src_l(k - delay) : 0, r = k >= delay ? src_r(k - delay) : 0;
            int16_t wl = side == 2 ? r : l, wr = side == 1 ? l : r;
            if (out[2 * i] != wl || out[2 * i + 1] != wr) {
                CHECK(out[2 * i] == wl && out[2 * i + 1] == wr);
                return;
            }
        }
        checks++;
    }
}

int main(void)
{
    /* --- Le réglage gardé : 0 = jamais réglé, sinon des pas de 5 ms, aller et retour */
    CHECK(duo_delay_ms(0) == DUO_DELAY_DEFAULT_MS);
    for (unsigned ms = 0; ms <= DUO_DELAY_MAX_MS; ms += DUO_DELAY_STEP_MS) {
        uint8_t st = duo_delay_store((uint16_t)ms);
        CHECK(st != 0 && duo_delay_ms(st) == ms);
    }
    CHECK(duo_delay_ms(duo_delay_store(0)) == 0);            /* « 0 ms » se garde, et n'est pas « jamais réglé » */
    CHECK(duo_delay_ms(duo_delay_store(1003)) == 1000 && duo_delay_ms(duo_delay_store(5000)) == 1000);
    CHECK(duo_delay_ms(duo_delay_store(7)) == 5 && duo_delay_ms(duo_delay_store(8)) == 10);
    CHECK(duo_delay_ms(255) == DUO_DELAY_MAX_MS);            /* valeur gardée abîmée : bornée */

    /* --- Sans enceinte : le bloc ressort tel quel, dès le premier */
    start();
    {
        int16_t out[2 * BLOCK], in[2 * BLOCK];
        for (int b = 0; b < 300; b++) {
            for (uint32_t i = 0; i < BLOCK; i++) {
                in[2 * i] = src_l(pos + i);
                in[2 * i + 1] = src_r(pos + i);
            }
            block(out, BLOCK);
            CHECK(!memcmp(in, out, sizeof in));
        }
    }

    /* --- Chaque retard, à la trame près : avant le premier son, du silence */
    static const uint32_t delays[] = {0, 1, 239, 240, 480, 481, 12000, 44100, 48000};
    for (unsigned k = 0; k < sizeof delays / sizeof delays[0]; k++) {
        start();
        duo_set(&d, delays[k], DUO_BOTH);
        expect(delays[k], 0, BLOCK, 400);
    }
    /* --- Blocs de toutes tailles */
    start();
    duo_set(&d, 12345, DUO_BOTH);
    for (uint32_t n = 1; n <= 4096; n = n * 2 + 1)
        expect(12345, 0, n, 12);

    /* --- Stéréo : le poste ne joue que sa voie, retardée ; l'enceinte que l'autre, sans retard */
    for (int m = DUO_LEFT; m <= DUO_RIGHT; m++) {
        start();
        duo_set(&d, 9600, (duo_mode_t)m);
        expect(9600, m == DUO_LEFT ? 1 : 2, BLOCK, 100);
        int16_t tap[2 * BLOCK];
        for (int b = 0; b < 3; b++) {
            for (uint32_t i = 0; i < BLOCK; i++) {
                tap[2 * i] = src_l(i);
                tap[2 * i + 1] = src_r(i);
            }
            duo_remote(&d, tap, BLOCK);
            if (b)              /* après le fondu */
                for (uint32_t i = 0; i < BLOCK; i++) {
                    int16_t want = m == DUO_LEFT ? src_r(i) : src_l(i);
                    CHECK(tap[2 * i] == want && tap[2 * i + 1] == want);
                }
        }
    }
    /* --- Les deux jouent tout, ou le poste se tait : l'enceinte garde sa stéréo, intacte */
    for (int m = DUO_OFF; m <= DUO_BOTH; m++) {
        start();
        duo_set(&d, 4800, (duo_mode_t)m);
        int16_t tap[2 * BLOCK], ref[2 * BLOCK];
        for (uint32_t i = 0; i < BLOCK; i++) {
            ref[2 * i] = tap[2 * i] = src_l(i);
            ref[2 * i + 1] = tap[2 * i + 1] = src_r(i);
        }
        duo_remote(&d, tap, BLOCK);
        CHECK(!memcmp(tap, ref, sizeof tap));
    }
    /* --- Retour de la stéréo aux deux voies : l'enceinte retrouve tout */
    start();
    duo_set(&d, 0, DUO_LEFT);
    {
        int16_t tap[2 * BLOCK];
        memset(tap, 0, sizeof tap);
        duo_remote(&d, tap, BLOCK);
        duo_set(&d, 0, DUO_OFF);
        for (int b = 0; b < 2; b++) {
            for (uint32_t i = 0; i < BLOCK; i++) {
                tap[2 * i] = 1000;
                tap[2 * i + 1] = -3000;
            }
            duo_remote(&d, tap, BLOCK);
        }
        CHECK(tap[0] == 1000 && tap[1] == -3000 && tap[2 * BLOCK - 2] == 1000 && tap[2 * BLOCK - 1] == -3000);
    }

    /* --- Un mode inconnu (réglage abîmé) vaut « le poste se tait » : pas de partage des voies */
    start();
    duo_set(&d, 480, (duo_mode_t)9);
    expect(480, 0, BLOCK, 5);

    /* --- Changement de retard en cours d'écoute : un fondu sur un bloc, puis le nouveau retard exact.
     *     Sur un son constant rien ne bouge ; sur un son quelconque la sortie reste entre l'ancien et
     *     le nouveau, donc sans dépassement ni claquement. */
    start();
    duo_set(&d, 4800, DUO_BOTH);
    {
        int16_t out[2 * BLOCK];
        for (int b = 0; b < 200; b++) {      /* plus que l'anneau : il ne contient plus que ce son */
            for (uint32_t i = 0; i < BLOCK; i++)
                out[2 * i] = out[2 * i + 1] = 12345;
            duo_local(&d, out, BLOCK);
        }
        for (int step = 0; step < 40; step++) {
            duo_set(&d, (uint32_t)(step * 1201 % 48001), step % 4 < 2 ? DUO_BOTH : DUO_LEFT);
            for (uint32_t i = 0; i < BLOCK; i++)
                out[2 * i] = out[2 * i + 1] = 12345;
            duo_local(&d, out, BLOCK);
            for (uint32_t i = 0; i < BLOCK; i++)
                CHECK(out[2 * i] == 12345 && out[2 * i + 1] == 12345);
        }
    }
    start();
    duo_set(&d, 0, DUO_BOTH);
    expect(0, 0, BLOCK, 60);
    for (int step = 0; step < 200; step++) {
        static const uint32_t to[] = {240, 0, 48000, 13, 4800, 4805, 4795, 30000};
        uint32_t old = d.delay, now = to[step % 8];
        duo_set(&d, now, DUO_BOTH);
        int16_t out[2 * BLOCK];
        uint32_t p0 = pos;
        block(out, BLOCK);
        for (uint32_t i = 0; i < BLOCK; i++) {
            uint32_t k = p0 + i;
            int a = k >= old ? src_l(k - old) : 0, b = k >= now ? src_l(k - now) : 0;
            int lo = a < b ? a : b, hi = a < b ? b : a;
            CHECK(out[2 * i] >= lo && out[2 * i] <= hi);
        }
        /* la dernière trame du fondu est déjà celle du nouveau retard */
        uint32_t k = p0 + BLOCK - 1;
        CHECK(out[2 * BLOCK - 2] == (k >= now ? src_l(k - now) : 0));
        expect(now, 0, BLOCK, 3);
    }
    /* --- Extrêmes : le fondu entre -32768 et 32767 ne déborde pas (un débordement du calcul ferait
     *     repartir la valeur de l'autre côté : la sortie ne serait plus monotone) */
    start();
    duo_set(&d, 480, DUO_BOTH);
    {
        int16_t out[2 * BLOCK];
        for (int b = 0; b < 3; b++) {           /* le poste joue, retardé, un bloc au plus bas */
            for (uint32_t i = 0; i < BLOCK; i++)
                out[2 * i] = out[2 * i + 1] = -32768;
            duo_local(&d, out, BLOCK);
        }
        for (uint32_t i = 0; i < BLOCK; i++)    /* puis un bloc au plus haut, et le retard est retiré */
            out[2 * i] = out[2 * i + 1] = 32767;
        duo_set(&d, 0, DUO_BOTH);
        duo_local(&d, out, BLOCK);              /* fondu de -32768 (ancien retard) vers 32767 (sans retard) */
        CHECK(out[0] < -32000 && out[2 * BLOCK - 2] == 32767);
        for (uint32_t i = 1; i < BLOCK; i++)
            CHECK(out[2 * i] >= out[2 * i - 2] && out[2 * i + 1] >= out[2 * i - 1]);
        for (uint32_t i = 0; i < BLOCK; i++)    /* et l'inverse */
            out[2 * i] = out[2 * i + 1] = -32768;
        duo_set(&d, 480, DUO_BOTH);
        duo_local(&d, out, BLOCK);              /* de -32768 (sans retard) vers 32767 (le bloc d'avant) */
        CHECK(out[0] < -32000 && out[2 * BLOCK - 2] == 32767);
        for (uint32_t i = 1; i < BLOCK; i++)
            CHECK(out[2 * i] >= out[2 * i - 2]);
    }
    /* --- L'anneau vidé (la sortie audio redémarre) : plus rien d'avant ne ressort, le réglage reste */
    start();
    duo_set(&d, 4800, DUO_LEFT);
    expect(4800, 1, BLOCK, 30);
    duo_flush(&d);
    {
        int16_t out[2 * BLOCK];
        for (int b = 0; b < 10; b++) {          /* 4800 trames de retard : dix blocs de silence */
            for (uint32_t i = 0; i < BLOCK; i++)
                out[2 * i] = out[2 * i + 1] = 1111;
            duo_local(&d, out, BLOCK);
            for (uint32_t i = 0; i < 2 * BLOCK; i++)
                CHECK(out[i] == 0);
        }
        for (uint32_t i = 0; i < BLOCK; i++)
            out[2 * i] = out[2 * i + 1] = 2222;
        duo_local(&d, out, BLOCK);
        CHECK(out[0] == 1111 && out[2 * BLOCK - 1] == 1111 && d.delay == 4800 && d.local == 1);
    }

    /* --- Retard plus long que l'anneau : borné, rien ne sort de l'anneau (vérifié par ASan) */
    start();
    duo_set(&d, 0xFFFFFFFFu, DUO_BOTH);
    expect(CAP - BLOCK, 0, BLOCK, 300);
    /* --- Bloc vide, ou plus grand que l'anneau : ignoré */
    {
        static int16_t big[2 * (CAP + 8)];
        uint32_t wr = d.wr;
        duo_local(&d, big, 0);
        duo_local(&d, big, CAP);
        duo_local(&d, big, CAP + 8);
        CHECK(d.wr == wr);
    }

    /* --- Des jours d'écoute : le compteur de trames fait le tour de 2^32 sans à-coup */
    start();
    duo_set(&d, 24000, DUO_BOTH);
    expect(24000, 0, BLOCK, 200);
    d.wr = 0xFFFFFFFFu - 3 * BLOCK + 17;
    /* l'anneau ne connaît que les positions modulo sa taille : on le remplit de nouveau, puis on
     * passe le tour */
    {
        uint32_t base = pos, wr0 = d.wr;
        int16_t out[2 * BLOCK];
        for (int b = 0; b < 400; b++) {
            uint32_t p0 = pos;
            block(out, BLOCK);
            if (p0 - base >= 24000)
                for (uint32_t i = 0; i < BLOCK; i += 97)
                    CHECK(out[2 * i] == src_l(p0 + i - 24000) && out[2 * i + 1] == src_r(p0 + i - 24000));
        }
        CHECK(d.wr < wr0);      /* le tour est passé */
    }

    printf("poste et enceinte ensemble : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
