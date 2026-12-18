/* Essai sur le poste du rééchantillonneur 44,1 → 48 kHz (firmware/App/bt/resample.c).
 *
 *   cc -O2 -I../../firmware/App/bt test_resample.c ../../firmware/App/bt/resample.c -lm -o test_resample && ./test_resample
 *
 * Pour plusieurs fréquences : nombre de trames produites, fréquence et niveau du sinus en
 * sortie, niveau de tout ce qui n'est pas ce sinus (bruit, images, distorsion).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "resample.h"

#define PI 3.14159265358979323846
#define IN_RATE 44100
#define OUT_RATE 48000
#define SECONDS 2

/* Amplitude et phase d'un sinus de fréquence f dans x (corrélation), puis énergie du reste */
static void analyse(const double *x, int n, double f, double *amp_db, double *rest_db)
{
    double c = 0, s = 0;
    for (int i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * cos(2 * PI * i / (n - 1));   /* fenêtre de Hann */
        c += w * x[i] * cos(2 * PI * f * i / OUT_RATE);
        s += w * x[i] * sin(2 * PI * f * i / OUT_RATE);
    }
    double a = 2 * sqrt(c * c + s * s) / (0.5 * n), ph = atan2(c, s);
    double rest = 0, tot = 0;
    for (int i = 0; i < n; i++) {
        double e = x[i] - a * sin(2 * PI * f * i / OUT_RATE + ph);
        rest += e * e;
        tot += x[i] * x[i];
    }
    *amp_db = 20 * log10(a / 32768.0);
    *rest_db = 10 * log10(rest / tot);
}

int main(void)
{
    static const double freqs[] = {100, 1000, 5000, 10000, 15000, 18000, 20000};
    int n_in = IN_RATE * SECONDS, fail = 0;
    int16_t *in = malloc(sizeof(int16_t) * 2 * n_in);
    int16_t *out = malloc(sizeof(int16_t) * 2 * RS441_MAX_OUT(n_in));
    double *mono = malloc(sizeof(double) * RS441_MAX_OUT(n_in));
    printf("fréquence   trames sorties   niveau (dBFS)   reste (dB)\n");
    for (unsigned k = 0; k < sizeof freqs / sizeof freqs[0]; k++) {
        double f = freqs[k];
        for (int i = 0; i < n_in; i++) {
            in[2 * i] = (int16_t)lrint(16384.0 * sin(2 * PI * f * i / IN_RATE));   /* -6 dBFS */
            in[2 * i + 1] = (int16_t)-in[2 * i];
        }
        rs441_t r;
        rs441_init(&r);
        /* par blocs de 240 trames, comme les paquets de la liaison */
        uint32_t made = 0;
        for (int i = 0; i < n_in; i += 240)
            made += rs441_process(&r, in + 2 * i, n_in - i < 240 ? n_in - i : 240, out + 2 * made);
        for (uint32_t i = 0; i < made; i++) {
            mono[i] = out[2 * i];
            if (out[2 * i + 1] != -out[2 * i] && abs(out[2 * i + 1] + out[2 * i]) > 1)
                fail = 1;   /* les deux voies doivent rester opposées */
        }
        double amp, rest;
        analyse(mono + 1000, (int)made - 2000, f, &amp, &rest);
        int ok = made >= (uint32_t)OUT_RATE * SECONDS - 2 && made <= (uint32_t)OUT_RATE * SECONDS + 2;
        ok = ok && (f > 16000 || (amp > -6.5 && amp < -5.5)) && (f > 16000 || rest < -55);
        printf("%6.0f Hz   %8u         %7.2f         %7.1f   %s\n", f, made, amp, rest, ok ? "ok" : "HORS TOLÉRANCE");
        fail |= !ok;
    }
    printf(fail ? "ÉCHEC\n" : "tout est dans les tolérances\n");
    return fail;
}
