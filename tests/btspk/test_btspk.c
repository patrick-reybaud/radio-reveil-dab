/* Essai sur le poste de la conversion 48 → 44,1 kHz vers l'enceinte (firmware/App/bt/btspk.c).
 *
 *   cc -O2 -Istubs -I../../firmware/App/bt -DBTSPK_SDRAM= test_btspk.c ../../firmware/App/bt/btspk.c -lm -o test_btspk && ./test_btspk
 *
 * La « sortie audio » produit un sinus à 48 kHz × (1 + dérive) par blocs de 480 trames (10 ms) ;
 * « l'ESP32 » consomme 44 100 trames par seconde par paquets de 240 au plus. On vérifie la
 * fréquence et la pureté du sinus converti, et que la correction suit la dérive sans perte. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "FreeRTOS.h"
#include "btspk.h"

TickType_t test_ticks;
void (*test_tap)(const int16_t *, uint32_t);

#define PI 3.14159265358979323846

/* Ajuste un sinus (fréquence cherchée à ±300 ppm de f, amplitude, phase) sur une fenêtre de n
 * trames : la correction d'horloge décale la fréquence de quelques ppm, normalement. Retourne le
 * niveau en dBFS ; *rest_db reçoit l'énergie de tout le reste (bruit, repliements, distorsion). */
static double analyse(const double *x, int n, double f, double fs, double *rest_db)
{
    double best_a = -1, best_f = f, best_ph = 0;
    for (int k = -60; k <= 60; k++) {
        double ff = f * (1 + k * 5e-6), c = 0, s = 0;
        for (int i = 0; i < n; i++) {
            double w = 0.5 - 0.5 * cos(2 * PI * i / (n - 1));
            c += w * x[i] * cos(2 * PI * ff * i / fs);
            s += w * x[i] * sin(2 * PI * ff * i / fs);
        }
        double a = 2 * sqrt(c * c + s * s) / (0.5 * n);
        if (a > best_a) {
            best_a = a;
            best_f = ff;
            best_ph = atan2(c, s);
        }
    }
    double rest = 0, tot = 0;
    for (int i = n / 8; i < n - n / 8; i++) {   /* bords de fenêtre écartés */
        double e = x[i] - best_a * sin(2 * PI * best_f * i / fs + best_ph);
        rest += e * e;
        tot += x[i] * x[i];
    }
    *rest_db = 10 * log10(rest / tot);
    return 20 * log10(best_a / 32768.0);
}

static TickType_t clock_ms;   /* le temps continue d'un essai à l'autre, comme sur la carte */

static int run(double freq, double drift_ppm, int seconds, int verbose)
{
    int16_t blk[480 * 2], pkt[240 * 2];
    int out_n = 44100 * seconds;
    double *out = malloc(sizeof(double) * (size_t)out_n);
    btspk_enable(true);
    double in_rate = 48000.0 * (1 + drift_ppm * 1e-6), t_in = 0, ph = 0;
    int made = 0, starved = 0, start_ms = -1;
    double ppm_sum = 0;
    int ppm_n = 0;   /* correction moyenne sur la dernière minute */
    for (int ms = 0; made < out_n; ms++) {
        test_ticks = ++clock_ms;
        /* sortie audio : blocs de 480 trames quand leur heure est venue */
        while (t_in <= ms / 1000.0) {
            for (int i = 0; i < 480; i++) {
                int16_t v = (int16_t)lrint(16384.0 * sin(ph));
                blk[2 * i] = v;
                blk[2 * i + 1] = (int16_t)-v;
                ph += 2 * PI * freq / in_rate;
            }
            test_tap(blk, 480);
            t_in += 480.0 / in_rate;
        }
        /* ESP32 : 44,1 trames par milliseconde, à partir du premier son disponible */
        if (start_ms < 0) {
            uint32_t n = btspk_produce(pkt, 1);
            if (!n)
                continue;
            start_ms = ms;
            out[made++] = pkt[0];
        }
        int due = (int)((long long)(ms - start_ms + 1) * 441 / 10) - made;
        while (due > 0 && made < out_n) {
            int want = due < 240 ? due : 240;
            uint32_t n = btspk_produce(pkt, (uint32_t)want);
            if (!n) {
                if (made)
                    starved++;
                break;
            }
            for (uint32_t i = 0; i < n && made < out_n; i++)
                out[made++] = pkt[2 * i];
            due -= (int)n;
        }
        if (ms % 1000 == 0 && made > out_n - 44100 * 60) {
            btspk_stats_t t;
            btspk_stats(&t);
            ppm_sum += t.ppm;
            ppm_n++;
        }
        if (verbose > 1 && ms % 60000 == 0) {
            btspk_stats_t t;
            btspk_stats(&t);
            printf("   t=%2d s  avance %4lu  correction %+5ld ppm\n", ms / 1000, (unsigned long)t.level, (long)t.ppm);
        }
    }
    btspk_stats_t st;
    btspk_stats(&st);
    /* trois fenêtres de 8192 trames, à la fin de l'essai (régime établi) */
    double rest = -200, amp = 0;
    for (int w = 0; w < 3; w++) {
        double r, a = analyse(out + out_n - 44100 * 10 + w * 44100 * 3, 8192, freq, 44100.0, &r);
        if (r > rest)
            rest = r;   /* la plus mauvaise des trois */
        amp = a;
    }
    /* la correction doit avoir rejoint la dérive (à 20 % près) sans perte ni attente */
    double ppm_mean = ppm_n ? ppm_sum / ppm_n : 0;
    /* Le reste croît comme la fréquence : c'est la légère variation de hauteur due à la correction
     * (quelques dizaines de ppm au plus, inaudible), pas de la distorsion. Seuil : -60 dB à 1 kHz,
     * relevé de 20 dB par décade, plus 15 dB quand la correction suit une forte dérive. */
    double limit = -60 + 20 * log10(freq / 1000) + (fabs(drift_ppm) > 100 ? 15 : 0);
    int ok = fabs(amp + 6.02) < 0.6 && rest < limit && !st.overruns && !starved &&
             fabs(ppm_mean - drift_ppm) <= 10 + 0.1 * fabs(drift_ppm);
    if (verbose)
        printf("%6.0f Hz, dérive %+5.0f ppm : niveau %6.2f dBFS, reste %6.1f dB, correction moyenne %+6.1f ppm, "
               "avance %4lu trames, pertes %lu, attentes %d  %s\n",
               freq, drift_ppm, amp, rest, ppm_mean, (unsigned long)st.level, (unsigned long)st.overruns,
               starved, ok ? "ok" : "HORS TOLÉRANCE");
    btspk_enable(false);
    free(out);
    return ok;
}

int main(void)
{
    int ok = 1;
    ok &= run(1000, 0, 300, 1);
    ok &= run(10000, 0, 300, 1);
    ok &= run(18000, 0, 300, 1);
    ok &= run(1000, 300, 600, 1);
    ok &= run(10000, -300, 600, 1);
    ok &= run(1000, 50, 600, 1);
    printf(ok ? "tout est dans les tolérances\n" : "ÉCHEC\n");
    return !ok;
}
