/* La vraie sortie audio (firmware/App/audio/audio_out.c), compilée sur Mac avec des bouchons à la place
 * de la carte, bloc après bloc comme dans son interruption : les bips de mesure et le volume propre à
 * chaque côté quand le poste et une enceinte jouent ensemble.   make -C tests/duo */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* (les sections de la carte, SDRAM et tampons DMA, n'existent pas ici) */
#define __attribute__(x)
#include "FreeRTOS.h"
#include "stm32h747i_discovery_audio.h"
TickType_t test_ticks;
GPIO_TypeDef test_gpio;

/* l'égaliseur du haut-parleur n'est pas l'objet : il laisse passer */
#include "eq.h"
void eq_set(const eq_user_t *u, uint8_t volume, uint32_t fs) { (void)u, (void)volume, (void)fs; }
void eq_process(int16_t *frames, uint32_t n) { (void)frames, (void)n; }
float eq_limiter_db(void) { return 0; }
unsigned eq_resets(void) { return 0; }

#include "../../firmware/App/audio/audio_out.c"

static int fails, checks;
#define CHECK(c) \
    do { \
        checks++; \
        if (!(c)) { \
            if (fails++ < 30) \
                printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); \
        } \
    } while (0)

/* --- ce que reçoit l'enceinte (la recopie), et ce que joue le poste */
static int16_t tap_out[DMA_FRAMES * 2], spk_out[DMA_FRAMES * 2];
static int tap_calls;
static void on_tap(const int16_t *f, uint32_t n)
{
    memcpy(tap_out, f, n * 4);
    tap_calls++;
}

#define PROG_L 9000
#define PROG_R (-6000)

/* Un bloc de 10 ms : la radio écrit son programme (une valeur fixe par voie), l'interruption le joue */
static void block(void)
{
    static int16_t prog[DMA_FRAMES * 2];
    for (uint32_t i = 0; i < DMA_FRAMES; i++) {
        prog[2 * i] = PROG_L;
        prog[2 * i + 1] = PROG_R;
    }
    audio_out_write(prog, DMA_FRAMES);
    test_ticks += 10;
    audio_out_amp_poll(true);
    memset(tap_out, 0, sizeof tap_out);
    fill(spk_out);
}

static void blocks(int n)
{
    while (n--)
        block();
}

static bool silent(const int16_t *x)
{
    for (uint32_t i = 0; i < DMA_FRAMES * 2; i++)
        if (x[i])
            return false;
    return true;
}

int main(void)
{
    static int16_t bl[DMA_FRAMES], br[DMA_FRAMES];
    audio_out_init();
    audio_out_volume(70);
    audio_out_tap(on_tap);
    blocks(100);                /* l'ampli démarre, les gains s'établissent */
    int32_t g = gain_target, tg = tap_gain_target;
    CHECK(g > 1000 && tg > 1000 && audio_out_amp_on());

    /* --- Sans rien demander : le programme, tel qu'avant, des deux côtés */
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && spk_out[1] == (PROG_R * g) >> 15);
    CHECK(tap_out[0] == (PROG_L * tg) >> 15 && tap_out[1] == (PROG_R * tg) >> 15 && audio_out_bips_left() == 0);

    /* --- Volume propre à chaque côté : chacun le sien, en dixièmes de dB, l'autre n'est pas touché */
    audio_out_duo_volumes(60, 0);           /* poste -6,0 dB */
    blocks(3);
    {
        int want = (int)((PROG_L * ((g * duo_att_local) >> 15)) >> 15);
        CHECK(abs(spk_out[0] - want) <= 1 && abs(spk_out[0] * 1995 / 1000 - ((PROG_L * g) >> 15)) < 12);
        CHECK(tap_out[0] == (PROG_L * tg) >> 15);
    }
    audio_out_duo_volumes(0, 200);          /* enceinte -20,0 dB */
    blocks(3);
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && abs(tap_out[0] * 10 - ((PROG_L * tg) >> 15)) < 12);
    audio_out_duo_volumes(255, 255);        /* hors bornes : -20 dB, pas davantage */
    blocks(3);
    CHECK(abs(spk_out[0] * 10 - ((PROG_L * g) >> 15)) < 12);
    audio_out_duo_volumes(100, 100);        /* gardé pour la suite : les bips n'en tiennent pas compte */
    audio_out_duo(DUO_BOTH, 300);           /* ni du retard du poste */
    blocks(40);

    /* --- Poste et enceinte ensemble : la même courbe de volume des deux côtés, donc l'équilibre réglé à un
     * volume vaut à tous. (Seule, l'enceinte garde sa pente douce : premier essai de ce fichier.) */
    CHECK(tg > 2 * g);
    for (int v = 100; v >= 30; v -= 10) {
        audio_out_volume((uint8_t)v);
        blocks(40);
        CHECK(spk_out[0] != 0 && abs(spk_out[0] - tap_out[0]) <= 1);
    }
    audio_out_volume(70);
    blocks(40);
    int32_t bg = volume_gain(85);           /* les bips ont leur volume, le même des deux côtés */
    CHECK(bg > 2 * g);

    /* --- Bips : une seconde de silence (l'ampli démarre), puis les cycles, puis le programme revient */
    CHECK(audio_out_bips(2, 85) && audio_out_bips_left() == 2);
    block();                                /* le programme s'efface en un bloc */
    for (int b = 1; b < 100; b++) {
        block();
        /* l'enceinte se tait tout de suite ; le poste finit de jouer ce que sa ligne à retard tenait
         * encore (300 ms), puis se tait : le silence de départ dure plus que le plus long retard */
        CHECK(silent(tap_out) && audio_out_bips_left() == 2);
        if (b > 31)
            CHECK(silent(spk_out));
        else if (b < 29)
            CHECK(!silent(spk_out));
    }
    CHECK(BIPS_LEAD >= (int32_t)(DUO_DELAY_MAX_MS * BIPS_RATE / 1000u));
    bips_init();
    int first_spk = -1, first_tap = -1;
    for (int b = 0; b < 2 * 400; b++) {
        block();
        bips_render((uint32_t)b * DMA_FRAMES, bl, br, DMA_FRAMES);
        for (uint32_t i = 0; i < DMA_FRAMES; i++) {
            int ws = (bl[i] * bg) >> 15, wt = (br[i] * bg) >> 15;
            if (spk_out[2 * i] != ws || spk_out[2 * i + 1] != ws || tap_out[2 * i] != wt || tap_out[2 * i + 1] != wt) {
                CHECK(!"bips : un échantillon n'est pas celui attendu");
                b = 100000;
                break;
            }
            /* premier échantillon non nul de chaque côté : dans le même bloc, à quelques rangs près
             * (la fenêtre des balayages part de zéro, et ils ne passent pas par zéro au même instant) */
            if (first_spk < 0 && spk_out[2 * i])
                first_spk = b * (int)DMA_FRAMES + (int)i;
            if (first_tap < 0 && tap_out[2 * i])
                first_tap = b * (int)DMA_FRAMES + (int)i;
        }
        checks++;
        if (b < 2 * 400 - 1)
            CHECK(audio_out_bips_left() == (b < 399 ? 2 : 1));
    }
    CHECK(first_spk >= 0 && first_spk < 60 && first_tap >= 0 && first_tap < 60 && abs(first_spk - first_tap) < 30);
    CHECK(audio_out_bips_left() == 0);
    blocks(60);                             /* le programme revient, avec le retard du poste et les volumes */
    CHECK(abs(spk_out[0] - (int)((PROG_L * ((g * duo_att_local) >> 15)) >> 15)) <= 1 && tap_out[0] != 0);

    /* --- Poste coupé par l'enceinte (« le poste se tait ») : il joue quand même ses bips, ampli en marche */
    audio_out_mute_internal(true);
    blocks(400);                            /* l'ampli s'éteint, faute d'usage */
    CHECK(silent(spk_out) && !audio_out_amp_on());
    CHECK(audio_out_bips(1, 85));
    blocks(100);                            /* silence de départ : l'ampli a eu le temps de démarrer */
    CHECK(audio_out_amp_on());
    {
        long energy = 0;
        for (int b = 0; b < 400; b++) {
            block();
            for (uint32_t i = 0; i < DMA_FRAMES; i++)
                energy += abs(spk_out[2 * i]);
            bips_render((uint32_t)b * DMA_FRAMES, bl, br, DMA_FRAMES);
            if (b == 4)                     /* au cœur du premier balayage : à plein niveau */
                CHECK(spk_out[2 * 100] == (bl[100] * bg) >> 15 && bl[100] != 0);
        }
        CHECK(energy > 1000000);
    }
    blocks(2);
    CHECK(silent(spk_out) && audio_out_bips_left() == 0);       /* finis : il se tait de nouveau */
    audio_out_mute_internal(false);
    blocks(100);

    /* --- Arrêt demandé en cours : dès le bloc suivant */
    CHECK(audio_out_bips(30, 85) && audio_out_bips_left() == 30);
    blocks(150);
    CHECK(!silent(tap_out) || !silent(spk_out) || audio_out_bips_left() == 30);
    CHECK(audio_out_bips(0, 0) && audio_out_bips_left() == 0);
    blocks(3);
    CHECK(tap_out[0] != 0);                                     /* le programme : l'enceinte tout de suite, */
    blocks(32);
    CHECK(spk_out[0] != 0 && tap_out[0] != 0);                  /* le poste après son retard, donc ensemble à l'oreille */
    /* une demande pendant une autre : la nouvelle repart de son début */
    CHECK(audio_out_bips(3, 85));
    blocks(250);
    CHECK(audio_out_bips(1, 85) && audio_out_bips_left() == 1);
    block();
    blocks(50);
    CHECK(silent(spk_out) && audio_out_bips_left() == 1);       /* de nouveau dans le silence de départ */
    blocks(49 + 400);
    CHECK(audio_out_bips_left() == 0);

    /* --- Station à 32 kHz : refusés ; des bips en cours s'arrêtent au changement de fréquence */
    audio_out_bips(5, 85);
    blocks(120);
    audio_out_set_rate(32000);
    CHECK(audio_out_bips_left() == 0 && !audio_out_bips(2, 85) && audio_out_bips_left() == 0);
    CHECK(audio_out_bips(0, 0));
    audio_out_set_rate(48000);
    CHECK(audio_out_bips(1, 85) && audio_out_bips_left() == 1);
    audio_out_bips(0, 0);

    /* --- Volume d'écoute sous le seuil de l'ampli (la radio passe false) : les bips l'allument, à leur volume */
    audio_out_volume(3);
    for (int i = 0; i < 1200; i++) {
        test_ticks += 10;
        audio_out_amp_poll(false);
        fill(spk_out);
    }
    CHECK(!audio_out_amp_on());
    CHECK(audio_out_bips(1, 85));
    {
        long energy = 0;
        for (int b = 0; b < 500; b++) {
            test_ticks += 10;
            audio_out_amp_poll(false);
            fill(spk_out);
            if (b == 100)
                CHECK(audio_out_amp_on());
            for (uint32_t i = 0; i < DMA_FRAMES; i++)
                energy += abs(spk_out[2 * i]);
        }
        CHECK(energy > 1000000 && audio_out_bips_left() == 0);
    }
    for (int i = 0; i < 1200; i++) {
        test_ticks += 10;
        audio_out_amp_poll(false);
        fill(spk_out);
    }
    CHECK(!audio_out_amp_on());

    /* --- Enceinte seule, à son propre maximum : la même courbe au-dessus de 50, plus bas en dessous, sans saut */
    {
        audio_out_duo(DUO_OFF, 0);
        int32_t plain[101], full[101];
        for (int f = 0; f < 2; f++) {
            audio_out_tap_full(f);
            for (int v = 0; v <= 100; v++) {
                audio_out_volume((uint8_t)v);
                (f ? full : plain)[v] = tap_gain_target;
            }
        }
        CHECK(plain[0] == 0 && full[0] == 0 && full[100] == plain[100] && full[100] >= 32766);
        for (int v = 1; v <= 100; v++) {
            CHECK(full[v] > full[v - 1] && plain[v] > plain[v - 1]);
            CHECK(v >= 50 ? full[v] == plain[v] : full[v] < plain[v]);
            if (v > 1)
                CHECK(full[v] < full[v - 1] * 1.12 + 1);            /* moins d'un dB par pas */
        }
        CHECK(fabs(20 * log10(full[1] / 32767.0) + 49.25) < 0.2);
        /* dit pendant l'écoute : le volume en cours change aussitôt ; redit, rien ne bouge */
        audio_out_volume(10);
        audio_out_tap_full(false);
        CHECK(tap_gain_target == plain[10]);
        audio_out_tap_full(true);
        audio_out_tap_full(true);
        CHECK(tap_gain_target == full[10] && gain_target == volume_gain(10));
    }

    printf("sortie audio, bips et volumes par côté : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
