/* Égaliseur du haut-parleur (firmware/App/audio/eq.c), sur des sons purs et du bruit :
 *   - la courbe calculée est celle de l'étude (tools/egalisation.py), aux deux fréquences de sortie ;
 *   - ce qui sort des filtres suit cette courbe ;
 *   - sans correction, le son sort tel quel, les deux voies additionnées ;
 *   - le limiteur tient la pleine échelle quand un filtre relève le son, puis rend la main ;
 *   - le renfort à bas volume suit le volume ;
 *   - un filtre coupé puis rallumé pendant qu'un son joue ne fait pas claquer le haut-parleur ;
 *   - rien ne diverge sur du bruit, ni en changeant de réglage en cours de route. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eq.h"
#include "eq_presets.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { checks++; if (fabs((double)(a) - (double)(b)) > (tol)) { fails++; \
    printf("ÉCHEC ligne %d : %s = %.3f, attendu %.3f\n", __LINE__, #a, (double)(a), (double)(b)); } } while (0)

#define N 480
static int16_t buf[N * 2];

/* Joue `seconds` d'un son pur d'amplitude `amp` sur les deux voies ; retourne le niveau de sortie
 * (dB par rapport à l'entrée) mesuré sur la seconde moitié, et la crête atteinte. */
static double tone(double hz, double amp, uint32_t fs, double seconds, int *peak)
{
    uint32_t total = (uint32_t)(seconds * fs), done = 0;
    double sum = 0;
    uint32_t counted = 0;
    int pk = 0;
    while (done < total) {
        for (int i = 0; i < N; i++) {
            int16_t v = (int16_t)lrint(amp * sin(2 * M_PI * hz * (done + i) / fs));
            buf[2 * i] = buf[2 * i + 1] = v;
        }
        eq_process(buf, N);
        for (int i = 0; i < N; i++) {
            CHECK(buf[2 * i] == buf[2 * i + 1]);
            if (abs(buf[2 * i]) > pk)
                pk = abs(buf[2 * i]);
            if (done + i >= total / 2) {
                sum += (double)buf[2 * i] * buf[2 * i];
                counted++;
            }
        }
        done += N;
    }
    if (peak)
        *peak = pk;
    return 10 * log10(sum / counted / (amp * amp / 2));
}

int main(void)
{
    static const struct { float hz, db; } normal[] = {{50, -10.447f}, {88, -3.838f}, {120, -3.217f}, {175, -5.252f},
                                                       {300, -1.340f}, {1000, -0.075f}, {5000, -0.003f}, {10000, -0.001f}};
    static const struct { float hz, db; } nuit[] = {{50, -15.574f}, {88, -8.328f}, {120, -7.322f}, {175, -9.338f},
                                                     {300, -2.752f}, {1000, -0.114f}, {5000, -1.504f}, {10000, -2.892f}};
    eq_user_t u = {EQ_NORMAL, 0, 0, false};

    /* la courbe est celle de l'étude */
    for (unsigned i = 0; i < sizeof normal / sizeof normal[0]; i++)
        NEAR(eq_response_db(&u, 60, normal[i].hz), normal[i].db, 0.02);
    u.preset = EQ_NIGHT;
    for (unsigned i = 0; i < sizeof nuit / sizeof nuit[0]; i++)
        NEAR(eq_response_db(&u, 60, nuit[i].hz), nuit[i].db, 0.02);
    CHECK(eq_preset_count() == EQ_PRESET_COUNT && EQ_NORMAL == 0);
    for (uint8_t p = 0; p < eq_preset_count(); p++)
        CHECK(eq_preset_name(p)[0] && eq_preset_hint(p)[0]);
    CHECK(eq_preset_name(200) == eq_preset_name(EQ_NORMAL));     /* préréglage inconnu : « Normal » */

    /* ce qui sort des filtres suit la courbe, à 48 et à 32 kHz, pour chaque préréglage */
    static const double freqs[] = {60, 100, 175, 400, 1000, 3000, 8000};
    for (uint8_t p = 0; p < EQ_PRESET_COUNT; p++) {
        for (int r = 0; r < 2; r++) {
            uint32_t fs = r ? 32000 : 48000;
            u = (eq_user_t){p, 0, 0, false};
            eq_set(&u, 60, fs);
            for (unsigned i = 0; i < sizeof freqs / sizeof freqs[0]; i++) {
                /* la courbe affichée est calculée à 48 kHz : à 32 kHz l'écart reste infime sous 8 kHz */
                double want = eq_response_db(&u, 60, (float)freqs[i]);
                NEAR(tone(freqs[i], 4000, fs, 0.6, NULL), want, fs == 48000 || freqs[i] < 4000 ? 0.1 : 0.5);
            }
        }
    }

    /* sans correction : la demi-somme des deux voies, au bit près */
    u = (eq_user_t){EQ_FLAT, 0, 0, false};
    eq_set(&u, 60, 48000);
    for (int i = 0; i < N; i++) {      /* sommes paires et impaires, des deux signes */
        buf[2 * i] = (int16_t)(i * 37 - 9000);
        buf[2 * i + 1] = (int16_t)(5001 - i * 12);
    }
    eq_process(buf, N);
    for (int i = 0; i < N; i++)
        CHECK(buf[2 * i] == ((i * 37 - 9000) + (5001 - i * 12)) / 2 && buf[2 * i + 1] == buf[2 * i]);
    for (int i = 0; i < N; i++) {      /* deux voies opposées s'annulent */
        buf[2 * i] = 12000;
        buf[2 * i + 1] = -12000;
    }
    eq_process(buf, N);
    CHECK(buf[0] == 0 && buf[2 * N - 1] == 0);
    CHECK(eq_limiter_db() == 0.0f);

    /* graves et aigus : la cloche et le plateau font ce qu'ils annoncent */
    u = (eq_user_t){EQ_FLAT, 6, 0, false};
    NEAR(eq_response_db(&u, 60, EQ_BASS_HZ), 6.0, 0.05);
    NEAR(eq_response_db(&u, 60, 3000), 0.0, 0.1);
    u = (eq_user_t){EQ_FLAT, 0, -6, false};
    NEAR(eq_response_db(&u, 60, 16000), -6.0, 0.3);
    NEAR(eq_response_db(&u, 60, 300), 0.0, 0.1);
    u = (eq_user_t){EQ_FLAT, 100, -100, false};                  /* valeurs hors bornes : ramenées à ±6 */
    NEAR(eq_response_db(&u, 60, EQ_BASS_HZ), 6.0, 0.05);

    /* renfort à bas volume : rien à 50 et au-dessus, le maximum à 10, rien poste muet */
    u = (eq_user_t){EQ_FLAT, 0, 0, true};
    NEAR(eq_response_db(&u, 50, EQ_BASS_HZ), 0.0, 0.01);
    NEAR(eq_response_db(&u, 80, EQ_BASS_HZ), 0.0, 0.01);
    NEAR(eq_response_db(&u, 30, EQ_BASS_HZ), EQ_LOUD_BASS_DB / 2, 0.05);
    NEAR(eq_response_db(&u, 10, EQ_BASS_HZ), EQ_LOUD_BASS_DB, 0.05);
    NEAR(eq_response_db(&u, 5, EQ_BASS_HZ), EQ_LOUD_BASS_DB, 0.05);
    NEAR(eq_response_db(&u, 0, EQ_BASS_HZ), 0.0, 0.01);
    NEAR(eq_response_db(&u, 10, 16000), EQ_LOUD_TREBLE_DB, 0.2);
    eq_set(&u, 10, 48000);
    NEAR(tone(EQ_BASS_HZ, 2000, 48000, 0.6, NULL), EQ_LOUD_BASS_DB, 0.1);

    /* limiteur : pleine échelle à 150 Hz avec « Basses + » et graves au maximum (+7 dB demandés) */
    u = (eq_user_t){EQ_BASS, 6, 0, false};
    eq_set(&u, 100, 48000);
    CHECK(eq_response_db(&u, 100, 150) > 6.0f);
    int peak = 0;
    double out = tone(150, 32000, 48000, 1.0, &peak);
    CHECK(peak <= 32000);
    CHECK(out < 0.2 && out > -1.5);         /* tenu à la pleine échelle, pas écrasé */
    CHECK(eq_limiter_db() < -5.0f);
    /* puis un son faible : le limiteur rend la main en moins d'une demi-seconde */
    NEAR(tone(1000, 1000, 48000, 1.0, &peak), eq_response_db(&u, 100, 1000), 0.1);
    CHECK(eq_limiter_db() == 0.0f);

    /* Un filtre coupé puis rallumé pendant qu'un son joue : « Graves » de +6 à 0 puis à +6, sortie
     * de « Sans correction », préréglage qui reprend un filtre. D'un échantillon au suivant, la
     * sortie ne doit pas sauter de plus que ce que la pente du son explique (un son pur de 150 Hz à
     * 15 000 de crête avance de 300 par échantillon ; avec la mémoire d'un filtre resté en l'état,
     * le saut mesuré atteignait 14 800). */
    {
        static const eq_user_t seq[] = {
            {EQ_FLAT, 6, 0, false}, {EQ_FLAT, 0, 0, false}, {EQ_FLAT, 6, 0, false},      /* graves +6, 0, +6 */
            {EQ_NIGHT, 0, 0, false}, {EQ_NORMAL, 0, 0, false}, {EQ_NIGHT, 0, 0, false},   /* 4 filtres, 2, puis 4 */
            {EQ_FLAT, 0, 0, false}, {EQ_BASS, 0, -6, false}, {EQ_VOICE, 6, 6, false},
        };
        uint32_t t = 0;
        int prev = 0, worst = 0;
        for (unsigned k = 0; k < sizeof seq / sizeof seq[0]; k++) {
            eq_set(&seq[k], 60, 48000);
            for (int b = 0; b < 30; b++) {      /* 0,3 s par réglage */
                for (int i = 0; i < N; i++, t++)
                    buf[2 * i] = buf[2 * i + 1] = (int16_t)lrint(15000 * sin(2 * M_PI * 150 * t / 48000.0));
                eq_process(buf, N);
                for (int i = 0; i < N; i++) {
                    int step = abs(buf[2 * i] - prev);
                    if ((k || b || i) && step > worst)
                        worst = step;
                    prev = buf[2 * i];
                }
            }
        }
        /* le limiteur est sollicité par « Voix » avec graves +6 : sa pente la plus raide reste douce */
        CHECK(worst < 1500);
        if (worst >= 1500)
            printf("  saut le plus grand entre deux échantillons : %d\n", worst);
    }

    /* bruit à pleine échelle, réglages changés toutes les 50 ms : rien ne diverge */
    srand(1975);
    for (int k = 0; k < 400; k++) {
        u = (eq_user_t){(uint8_t)(rand() % EQ_PRESET_COUNT), (int8_t)(rand() % 13 - 6), (int8_t)(rand() % 13 - 6), rand() & 1};
        uint8_t vol = (uint8_t)(rand() % 101);
        eq_set(&u, vol, k & 1 ? 32000 : 48000);
        /* aucun filtre : le son passe tel quel, jusqu'à la pleine échelle ; sinon le limiteur le tient */
        bool raw = u.preset == EQ_FLAT && !u.bass && !u.treble && !(u.loudness && vol > 0 && vol < EQ_LOUD_VOLUME);
        for (int b = 0; b < 5; b++) {
            for (int i = 0; i < 2 * N; i++)
                buf[i] = (int16_t)(rand() % 65536 - 32768);
            eq_process(buf, N);
            for (int i = 0; i < N; i++)
                CHECK(abs(buf[2 * i]) <= (raw ? 32768 : 32000) && buf[2 * i] == buf[2 * i + 1]);
        }
    }
    CHECK(eq_resets() == 0);

    /* bloc plus long qu'une moitié de tampon, et bloc vide */
    u = (eq_user_t){EQ_NORMAL, 0, 0, false};
    eq_set(&u, 60, 48000);
    static int16_t big[2 * 1500];
    for (int i = 0; i < 1500; i++)
        big[2 * i] = big[2 * i + 1] = (int16_t)(3000 * sin(2 * M_PI * 1000 * i / 48000.0));
    eq_process(big, 1500);
    eq_process(big, 0);
    CHECK(abs(big[2 * 1499]) < 3100);

    if (fails)
        printf("égaliseur : %d échec(s) sur %d contrôles\n", fails, checks);
    else
        printf("égaliseur : tout passe (%d contrôles)\n", checks);
    return fails != 0;
}
