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
#define DB(out, prog) (20.0 * log10(fabs((double)(out)) / (prog)))
    audio_out_duo_volumes(0, 200, false);   /* enceinte -20,0 dB, seule */
    blocks(3);
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && abs(tap_out[0] * 10 - ((PROG_L * tg) >> 15)) < 12);
    audio_out_duo_volumes(0, 0, false);

    /* --- Poste et enceinte ensemble : la même courbe de volume des deux côtés, donc l'équilibre réglé à un
     * volume vaut à tous. (Seule, l'enceinte garde sa pente douce : premier essai de ce fichier.) */
    CHECK(tg > 2 * g);
    audio_out_duo(DUO_BOTH, 300);
    for (int v = 100; v >= 30; v -= 10) {
        audio_out_volume((uint8_t)v);
        blocks(40);
        CHECK(spk_out[0] != 0 && abs(spk_out[0] - tap_out[0]) <= 1);
    }
    /* une enceinte plus faible que le poste de `a` dB : cet écart entre les deux à tous les volumes, l'enceinte à son
     * maximum tout en haut, le poste comme sans elle tout en bas, et toute la molette sert */
    static const uint8_t faible[] = {30, 120, 200, 250, 255};
    for (unsigned k = 0; k < sizeof faible; k++) {
        double a = (faible[k] > 250 ? 250 : faible[k]) / 10.0, was_l = -200, was_r = -200;
        audio_out_duo_volumes(faible[k], 0, false);
        for (int v = 1; v <= 100; v++) {
            audio_out_volume((uint8_t)v);
            double l = 20 * log10(gain_target / 32767.0 * duo_att_local / 32768.0), r = 20 * log10(duo_tap_target / 32767.0);
            CHECK(fabs(r - l - a) < 0.12 && l > was_l && r > was_r && r <= 0.0 && l <= volume_gain((uint8_t)v));
            if (v == 1)
                CHECK(fabs(l + 49.5) < 0.5);
            if (v == 100)
                CHECK(duo_tap_target >= 32766 && fabs(l + a) < 0.05);
            was_l = l;
            was_r = r;
        }
        audio_out_volume(70);
        blocks(40);
        CHECK(fabs(DB(tap_out[0], PROG_L) - DB(spk_out[0], PROG_L) - a) < 0.3);
    }
    /* un réveil sonne : le poste à son volume entier, l'enceinte garde le sien */
    audio_out_duo_volumes(200, 0, true);
    blocks(40);
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && fabs(DB(tap_out[0], PROG_L) + 15.0 - 6.0) < 0.3);
    /* une enceinte plus forte : baissée d'autant, le poste ne change pas */
    audio_out_duo_volumes(0, 100, false);
    blocks(40);
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && fabs(DB(spk_out[0], PROG_L) - DB(tap_out[0], PROG_L) - 10.0) < 0.1);
    audio_out_volume(0);                    /* muet : muet des deux côtés */
    blocks(40);
    CHECK(silent(spk_out) && silent(tap_out));
    audio_out_duo_volumes(100, 0, false);   /* gardé pour la suite : les bips de mesure n'en tiennent pas compte, */
    blocks(40);                             /* ni du retard du poste */
    audio_out_volume(70);
    blocks(40);
    int32_t bl_g = db_gain(-20.0f), br_g = db_gain(-3.0f);      /* chaque côté a son niveau */
    CHECK(fabs(20 * log10(bl_g / 32767.0) + 20) < 0.01 && fabs(20 * log10(br_g / 32767.0) + 3) < 0.01);

    /* --- Bips : une seconde de silence (l'ampli démarre), puis les cycles, puis le programme revient */
    CHECK(audio_out_bips(2, -200, -30, false) && audio_out_bips_left() == 2);
    block();                                /* le programme s'efface en un bloc */
    for (int b = 1; b < 100; b++) {
        block();
        /* l'enceinte se tait tout de suite, à son grave près, qui la tient éveillée ; le poste finit de jouer ce que sa ligne à retard tenait
         * encore (300 ms), puis se tait : le silence de départ dure plus que le plus long retard */
        CHECK(audio_out_bips_left() == 2);
        for (uint32_t i = 0; i < DMA_FRAMES; i++)
            CHECK(tap_out[2 * i] == bips_hold((uint32_t)b * DMA_FRAMES + i, false) && tap_out[2 * i + 1] == tap_out[2 * i]);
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
        bips_render((uint32_t)b * DMA_FRAMES, bl, br, DMA_FRAMES, false);
        for (uint32_t i = 0; i < DMA_FRAMES; i++) {
            int ws = (bl[i] * bl_g) >> 15, wt = ((br[i] * br_g) >> 15) + bips_hold((uint32_t)b * DMA_FRAMES + i, false);
            if (spk_out[2 * i] != ws || spk_out[2 * i + 1] != ws || tap_out[2 * i] != wt || tap_out[2 * i + 1] != wt) {
                CHECK(!"bips : un échantillon n'est pas celui attendu");
                b = 100000;
                break;
            }
            /* premier échantillon non nul de chaque côté : dans le même bloc, à quelques rangs près
             * (la fenêtre des balayages part de zéro, et ils ne passent pas par zéro au même instant) */
            if (first_spk < 0 && spk_out[2 * i])
                first_spk = b * (int)DMA_FRAMES + (int)i;
            if (first_tap < 0 && br[i])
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
    CHECK(audio_out_bips(1, -75, -75, false));
    int32_t bg = db_gain(-7.5f);
    blocks(100);                            /* silence de départ : l'ampli a eu le temps de démarrer */
    CHECK(audio_out_amp_on());
    {
        long energy = 0;
        for (int b = 0; b < 400; b++) {
            block();
            for (uint32_t i = 0; i < DMA_FRAMES; i++)
                energy += abs(spk_out[2 * i]);
            bips_render((uint32_t)b * DMA_FRAMES, bl, br, DMA_FRAMES, false);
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
    CHECK(audio_out_bips(30, -75, -75, false) && audio_out_bips_left() == 30);
    blocks(150);
    CHECK(!silent(tap_out) || !silent(spk_out) || audio_out_bips_left() == 30);
    CHECK(audio_out_bips(0, 0, 0, false) && audio_out_bips_left() == 0);
    blocks(3);
    CHECK(tap_out[0] != 0);                                     /* le programme : l'enceinte tout de suite, */
    blocks(32);
    CHECK(spk_out[0] != 0 && tap_out[0] != 0);                  /* le poste après son retard, donc ensemble à l'oreille */
    /* une demande pendant une autre : la nouvelle repart de son début */
    CHECK(audio_out_bips(3, -75, -75, false));
    blocks(250);
    CHECK(audio_out_bips(1, -75, -75, false) && audio_out_bips_left() == 1);
    block();
    blocks(50);
    CHECK(silent(spk_out) && audio_out_bips_left() == 1);       /* de nouveau dans le silence de départ */
    blocks(49 + 400);
    CHECK(audio_out_bips_left() == 0);

    /* --- Station à 32 kHz : refusés ; des bips en cours s'arrêtent au changement de fréquence */
    audio_out_bips(5, -75, -75, false);
    blocks(120);
    audio_out_set_rate(32000);
    CHECK(audio_out_bips_left() == 0 && !audio_out_bips(2, -75, -75, false) && audio_out_bips_left() == 0);
    CHECK(audio_out_bips(0, 0, 0, false));
    audio_out_set_rate(48000);
    CHECK(audio_out_bips(1, -75, -75, false) && audio_out_bips_left() == 1);
    audio_out_bips(0, 0, 0, false);
    blocks(60);

    /* --- Essai à l'oreille : ceux du poste passent par son retard, ceux de l'enceinte non ; le niveau change en cours */
    CHECK(audio_out_bips(2, -120, 0, true));
    {
        int32_t gl = db_gain(-12.0f);
        const uint32_t late = 300 * BIPS_RATE / 1000;
        int wrong = 0;
        blocks(100);
        for (uint32_t b = 0; b < 400; b++) {
            block();
            bips_render(b * DMA_FRAMES, bl, br, DMA_FRAMES, true);
            for (uint32_t i = 0; i < DMA_FRAMES; i++)
                wrong += tap_out[2 * i] != ((br[i] * 32767) >> 15) + bips_hold(b * DMA_FRAMES + i, false);
            if (b * DMA_FRAMES >= late) {
                bips_render(b * DMA_FRAMES - late, bl, br, DMA_FRAMES, true);
                for (uint32_t i = 0; i < DMA_FRAMES; i++)
                    wrong += spk_out[2 * i] != (bl[i] * gl) >> 15 || spk_out[2 * i + 1] != spk_out[2 * i];
            } else {
                wrong += !silent(spk_out);
            }
        }
        CHECK(wrong == 0);
        audio_out_bips_level(-60, -100);
        CHECK(bips_gain_local == db_gain(-6.0f) && bips_gain_remote == db_gain(-10.0f) && audio_out_bips_left() == 1);
    }
    audio_out_bips(0, 0, 0, false);

    /* --- Volume d'écoute sous le seuil de l'ampli (la radio passe false) : les bips l'allument, à leur volume */
    audio_out_volume(3);
    for (int i = 0; i < 1200; i++) {
        test_ticks += 10;
        audio_out_amp_poll(false);
        fill(spk_out);
    }
    CHECK(!audio_out_amp_on());
    CHECK(audio_out_bips(1, -75, -75, false));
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

    /* --- Mesure par les micros du module : un silence, et dedans des bips éclair. Poste retardé de 300 ms,
     * soit 30 blocs. */
    audio_out_bips(0, 0, 0, false);
    audio_out_set_rate(48000);
    audio_out_mute_internal(false);
    audio_out_tap_full(false);
    audio_out_volume(70);
    audio_out_duo_volumes(0, 0, false);
    audio_out_duo(DUO_BOTH, 300);
    blocks(100);
    g = gain_target;
    CHECK(spk_out[0] == (PROG_L * g) >> 15 && tap_out[0] != 0 && !audio_out_flash_busy() && audio_out_amp_ready());
    CHECK(abs(audio_out_tap_level() - (-150)) <= 1);    /* volume 70, avec le poste : -15 dB */
    {
        static int16_t fl[BIPS_FLASH], fr[BIPS_FLASH];
        bips_flash(0, fl, fr, BIPS_FLASH);
        CHECK(BIPS_FLASH == 2 * DMA_FRAMES);
        CHECK(!audio_out_flash_fire(-300, 0) && !audio_out_flash_busy());       /* pas de bip sans silence */
        CHECK(audio_out_flash_mute(true) && audio_out_flash_busy() && audio_out_flash_muted());
        /* bloc 0 : le programme s'efface vers l'enceinte, et le poste est coupé à sa sortie, alors que son retard
         * garde encore 300 ms de programme */
        block();
        CHECK(spk_out[0] != 0 && abs(spk_out[2 * DMA_FRAMES - 2]) < 40 && abs(tap_out[2 * DMA_FRAMES - 2]) <= BIPS_HOLD_PEAK + 40);
        /* ensuite, aussi longtemps que le silence est tenu (ici 60 blocs) : rien au poste, rien que le son grave
         * vers l'enceinte */
        bool quiet = true, low = true, same = true;
        for (int k = 1; k <= 60; k++) {
            uint32_t hp = hold_pos;
            block();
            quiet = quiet && silent(spk_out);
            for (uint32_t i = 0; i < DMA_FRAMES; i++)
                low = low && tap_out[2 * i] == bips_hold(hp + i, false) && tap_out[2 * i + 1] == tap_out[2 * i];
        }
        CHECK(quiet && low);
        /* le bip : au bloc qui suit sa demande, deux blocs, au même échantillon des deux côtés, chacun à son
         * niveau (l'enceinte à fond) ; rien d'autre au poste */
        CHECK(audio_out_flash_fire(-300, 0));
        int32_t gl = bips_gain_local, gr = bips_gain_remote;
        CHECK(gl > 0 && gl < 2000 && gr == 32767);
        for (int k = 0; k < 2; k++) {
            uint32_t hp = hold_pos;
            block();
            for (uint32_t i = 0; i < DMA_FRAMES; i++) {
                uint32_t p = (uint32_t)k * DMA_FRAMES + i;
                same = same && spk_out[2 * i] == (fl[p] * gl) >> 15 && spk_out[2 * i + 1] == spk_out[2 * i] &&
                       tap_out[2 * i] == ((fr[p] * gr) >> 15) + bips_hold(hp + i, false);
            }
        }
        CHECK(same);
        /* après lui : le silence continue, le temps que le bip de l'enceinte arrive et que le module réponde */
        quiet = true;
        for (int k = 0; k < 40; k++) {
            block();
            quiet = quiet && silent(spk_out) && abs(tap_out[0]) <= BIPS_HOLD_PEAK;
        }
        CHECK(quiet && audio_out_flash_busy());
        /* un autre bip dans le même silence, à d'autres niveaux (seconde mesure du réglage guidé) */
        CHECK(audio_out_flash_fire(-240, -120));
        block();
        CHECK(spk_out[2 * 100] == (fl[100] * bips_gain_local) >> 15 && bips_gain_local > gl && bips_gain_remote < gr);
        blocks(2);
        CHECK(silent(spk_out) && abs(tap_out[0]) <= BIPS_HOLD_PEAK);
        /* silence levé : le programme reprend, tout de suite vers l'enceinte, 300 ms plus tard au poste */
        CHECK(audio_out_flash_mute(false) && !audio_out_flash_muted());
        blocks(3);
        CHECK(tap_out[0] == (PROG_L * duo_tap_target) >> 15 && silent(spk_out) && !audio_out_flash_busy());
        blocks(24);
        CHECK(silent(spk_out));
        blocks(6);
        CHECK(spk_out[0] == (PROG_L * g) >> 15);
        CHECK(!audio_out_flash_fire(-300, 0));          /* le silence est levé : plus de bip */

        /* Le retard corrigé pendant le silence (c'est le but) : toujours rien du programme d'avant au poste, même
         * avec un retard plus long, et la reprise à la nouvelle heure. 500 ms : 50 blocs. */
        CHECK(audio_out_flash_mute(true));
        blocks(20);
        audio_out_duo(DUO_BOTH, 500);
        quiet = true;
        for (int k = 0; k < 40; k++) {
            block();
            quiet = quiet && silent(spk_out);
        }
        CHECK(audio_out_flash_mute(false));
        for (int k = 0; k < 49; k++) {
            block();
            quiet = quiet && silent(spk_out);
        }
        CHECK(quiet && !audio_out_flash_busy());
        blocks(4);
        CHECK(spk_out[0] == (PROG_L * g) >> 15);
        audio_out_duo(DUO_BOTH, 300);
        blocks(60);

        /* Abandon presque aussitôt (un réveil sonne, l'enceinte s'en va) : le programme revient des deux côtés. Le
         * poste rejoue ce que son retard gardait ; le trou de ces 60 ms lui arrive 300 ms plus tard, en même
         * temps qu'à l'enceinte. */
        CHECK(audio_out_flash_mute(true));
        blocks(6);
        CHECK(audio_out_flash_mute(false));
        blocks(2);
        CHECK(tap_out[0] == (PROG_L * duo_tap_target) >> 15 && spk_out[0] == (PROG_L * g) >> 15 && !audio_out_flash_busy());
        blocks(27);
        CHECK(silent(spk_out));
        blocks(10);
        CHECK(spk_out[0] == (PROG_L * g) >> 15);

        /* Un bip demandé puis le silence levé avant qu'il ait fini : il s'arrête là */
        CHECK(audio_out_flash_mute(true));
        blocks(40);
        CHECK(audio_out_flash_fire(-300, 0));
        block();
        CHECK(!silent(spk_out));
        CHECK(audio_out_flash_mute(false));
        blocks(2);
        CHECK(tap_out[0] == (PROG_L * duo_tap_target) >> 15);
        blocks(40);

        /* Un silence oublié se lève de lui-même au bout de trente secondes, et le programme revient */
        CHECK(audio_out_flash_mute(true));
        blocks(2990);
        CHECK(audio_out_flash_muted() && abs(tap_out[0]) <= BIPS_HOLD_PEAK);
        blocks(20);
        CHECK(!audio_out_flash_muted() && !audio_out_flash_busy() && tap_out[0] == (PROG_L * duo_tap_target) >> 15);
        CHECK(!audio_out_flash_fire(-300, 0));
        /* redemandé sans avoir été levé par l'appelant (essai suivant de la même mesure) : il repart, pour
         * trente secondes de nouveau */
        CHECK(audio_out_flash_mute(true));
        blocks(3);
        CHECK(audio_out_flash_muted() && silent(spk_out) && abs(tap_out[0]) <= BIPS_HOLD_PEAK && audio_out_flash_fire(-300, 0));
        blocks(2995);
        CHECK(audio_out_flash_muted());
        blocks(20);
        CHECK(!audio_out_flash_muted());
        CHECK(audio_out_flash_mute(false));
        blocks(40);
        CHECK(spk_out[0] == (PROG_L * g) >> 15);

        /* Des bips de mesure passent devant ; pendant qu'ils jouent, et à 32 kHz, ni silence ni bip éclair */
        CHECK(audio_out_flash_mute(true));
        blocks(2);
        CHECK(audio_out_bips(1, -125, -125, false));
        block();
        CHECK(!audio_out_flash_muted() && !audio_out_flash_fire(-300, 0));
        CHECK(audio_out_flash_mute(false) && !audio_out_flash_mute(true));
        audio_out_bips(0, 0, 0, false);
        blocks(2);
        CHECK(!audio_out_flash_busy());
        audio_out_set_rate(32000);
        block();
        CHECK(!audio_out_flash_mute(true) && !audio_out_flash_busy());
        audio_out_set_rate(48000);
    }

    /* --- Radio 0.20.1. L'enceinte attend sa mesure (audio_out_tap_hold) : ni le programme ni les sonneries vers
     * elle, seulement le son qui la tient éveillée, 30 Hz, que l'on n'entend pas ; le poste joue comme
     * d'habitude. Aucune marche dans ce qu'elle reçoit (elle s'entendrait, elle) : ni quand le son monte ou
     * descend, ni d'un son à l'autre. */
    {
        audio_out_bips(0, 0, 0, false);
        audio_out_duo(DUO_BOTH, 300);
        audio_out_volume(70);
        blocks(100);
        g = gain_target;
        const int prog_tap = (PROG_L * duo_tap_target) >> 15, prog_spk = (PROG_L * g) >> 15;
        /* Le programme monte ou descend en un bloc, par pas entiers : il en reste une marche d'une vingtaine
         * d'unités au bout (-64 dBFS, sous le programme qu'on coupe ou qu'on rend ; comme avant cette version). Le
         * son qui tient l'enceinte éveillée, lui, n'en fait aucune : contrôlé à part, programme déjà éteint. */
        const int ramp = 40;
        CHECK(tap_out[0] == prog_tap && spk_out[0] == prog_spk && prog_tap > 500 && hold_gain == 0 && hold_pos == 0);
        const int16_t level = audio_out_tap_level();
        int prev = tap_out[2 * DMA_FRAMES - 2], worst = 0, cross = 0, top = 0;
        bool exact = true, plays = true;
        /* plus grand écart entre deux échantillons de suite vers l'enceinte, et passages par zéro */
#define FOLLOW() \
        for (uint32_t i = 0; i < DMA_FRAMES; i++) { \
            int now = tap_out[2 * i], gap = abs(now - prev); \
            worst = gap > worst ? gap : worst; \
            cross += (prev < 0 && now >= 0) || (prev >= 0 && now < 0); \
            top = abs(now) > top ? abs(now) : top; \
            prev = now; \
        }
        /* ce qu'elle reçoit est le son `loud` et rien d'autre, à pleine force */
#define ONLY(loud) \
        do { \
            uint32_t hp = hold_pos; \
            block(); \
            for (uint32_t i = 0; i < DMA_FRAMES; i++) \
                exact = exact && tap_out[2 * i] == bips_hold(hp + i, loud) && tap_out[2 * i + 1] == tap_out[2 * i]; \
            FOLLOW(); \
        } while (0)

        /* le programme s'efface vers elle en un bloc, pendant que le son monte de zéro ; le poste ne change pas */
        audio_out_tap_hold(true);
        block();
        FOLLOW();
        CHECK(abs(tap_out[2 * DMA_FRAMES - 2]) <= BIPS_HOLD_PEAK + ramp && worst <= ramp && spk_out[0] == prog_spk);
        /* deux secondes : 30 Hz à -40 dBFS et rien d'autre, le poste joue */
        block();                /* (la dernière marche du programme) */
        FOLLOW();
        CHECK(worst <= ramp);
        worst = cross = top = 0;
        for (int k = 0; k < 200; k++) {
            ONLY(false);
            plays = plays && spk_out[0] == prog_spk && spk_out[2 * DMA_FRAMES - 2] == prog_spk;
        }
        CHECK(exact && plays && abs(cross - 120) <= 1 && top <= BIPS_HOLD_PEAK && top >= BIPS_HOLD_PEAK - 3 && worst <= 2);
        /* (la mesure, elle, voit toujours le niveau que l'enceinte aurait : elle n'attend pas un son qu'elle retient) */
        CHECK(audio_out_tap_level() == level && level > -900 && !audio_out_flash_busy() && !audio_out_flash_muted());

        /* une sonnerie ou un signal du poste : dans le poste, pas vers elle */
        {
            static int16_t ring1[DMA_FRAMES * 2];
            for (uint32_t i = 0; i < DMA_FRAMES * 2; i++)
                ring1[i] = 12000;
            audio_out_overlay_volume(100);
            bool heard = false;
            for (int k = 0; k < 40; k++) {
                audio_out_overlay_write(ring1, DMA_FRAMES);
                ONLY(false);
                heard = heard || abs(spk_out[0]) > 2 * prog_spk;
            }
            CHECK(exact && heard);
            audio_out_overlay_flush();
            blocks(40);
            CHECK(spk_out[0] == prog_spk);
        }

        /* sa mesure : le silence se fait au poste, rien ne change pour elle (le son continue, sans marche), le bip
         * éclair lui parvient, à fond */
        {
            static int16_t fl[BIPS_FLASH], fr[BIPS_FLASH];
            bips_flash(0, fl, fr, BIPS_FLASH);
            prev = tap_out[2 * DMA_FRAMES - 2];
            worst = 0;
            CHECK(audio_out_flash_mute(true));
            for (int k = 0; k < 50; k++)
                ONLY(false);
            CHECK(exact && worst <= 2 && silent(spk_out) && audio_out_flash_fire(-300, 0));
            bool same = true;
            for (int k = 0; k < 2; k++) {
                uint32_t hp = hold_pos;
                block();
                for (uint32_t i = 0; i < DMA_FRAMES; i++)
                    same = same && tap_out[2 * i] == ((fr[k * DMA_FRAMES + i] * 32767) >> 15) + bips_hold(hp + i, false);
            }
            CHECK(same && bips_gain_remote == 32767);
            /* la mesure est coupée par le poste (pause, station qui change) : le silence est levé, le programme
             * revient au poste, et elle attend toujours */
            CHECK(audio_out_flash_mute(false));
            prev = tap_out[2 * DMA_FRAMES - 2];
            worst = 0;
            for (int k = 0; k < 40; k++)
                ONLY(false);
            CHECK(exact && worst <= 2 && spk_out[0] == prog_spk);
        }

        /* le son de recours (un bip de l'enceinte n'a pas été entendu) : le 30 Hz descend en un bloc, le 120 Hz
         * monte au suivant ; et retour de même */
        CHECK(audio_out_flash_mute(true));
        blocks(5);
        prev = tap_out[2 * DMA_FRAMES - 2];
        worst = cross = top = 0;
        audio_out_hold_loud(true);
        block();
        FOLLOW();
        CHECK(abs(tap_out[2 * DMA_FRAMES - 2]) <= 2 && tap_out[2 * DMA_FRAMES - 1] == tap_out[2 * DMA_FRAMES - 2] && worst <= 3);
        block();
        FOLLOW();
        cross = 0;
        for (int k = 0; k < 100; k++)
            ONLY(true);
        CHECK(exact && abs(cross - 240) <= 1 && top <= BIPS_HOLD_PEAK && top >= BIPS_HOLD_PEAK - 3 && worst <= 6 && silent(spk_out));
        audio_out_hold_loud(false);
        block();
        FOLLOW();
        CHECK(abs(tap_out[2 * DMA_FRAMES - 2]) <= 2 && worst <= 6);
        block();
        FOLLOW();
        cross = 0;
        for (int k = 0; k < 100; k++)
            ONLY(false);
        CHECK(exact && abs(cross - 60) <= 1 && worst <= 6);

        /* mesure finie : le silence est levé et le son lui est rendu. Le programme lui revient en un bloc, le
         * 30 Hz descend en même temps ; 300 ms plus tard au poste, donc ensemble à l'oreille. */
        worst = 0;
        CHECK(audio_out_flash_mute(false));
        audio_out_tap_hold(false);
        block();
        FOLLOW();
        block();
        FOLLOW();
        CHECK(tap_out[0] == prog_tap && tap_out[2 * DMA_FRAMES - 2] == prog_tap && worst <= ramp && hold_gain == 0 && hold_pos == 0);
        CHECK(silent(spk_out));
        blocks(32);
        CHECK(spk_out[0] == prog_spk && tap_out[0] == prog_tap);

        /* sans silence de mesure (elle joue quand même : poste qui se tait, réveil, mesure manquée) : de même */
        audio_out_tap_hold(true);
        blocks(30);
        CHECK(abs(tap_out[0]) <= BIPS_HOLD_PEAK && spk_out[0] == prog_spk);
        audio_out_tap_hold(false);
        blocks(2);
        CHECK(tap_out[0] == prog_tap && spk_out[0] == prog_spk && hold_gain == 0);

        /* l'enceinte s'en va pendant qu'elle attend, une autre vient : le son repart de zéro, sans marche */
        audio_out_tap_hold(true);
        blocks(13);
        audio_out_tap(NULL);
        blocks(5);
        CHECK(hold_gain == 0 && hold_pos == 0);
        audio_out_tap(on_tap);
        block();
        CHECK(tap_out[0] == 0 && abs(tap_out[2 * DMA_FRAMES - 2]) <= BIPS_HOLD_PEAK);
        audio_out_tap_hold(false);
        blocks(40);
        CHECK(tap_out[0] == prog_tap);
#undef FOLLOW
#undef ONLY
    }


    printf("sortie audio, bips et volumes par côté : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
