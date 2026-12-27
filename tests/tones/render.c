/* Rend chaque sonnerie dans un fichier WAV pour l'écouter sur le Mac et vérifie les niveaux.
 *   cc -O2 -I../../firmware/App/audio render.c ../../firmware/App/audio/tones.c -lm -o render
 *   ./render <dossier> [secondes]                                                       */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tones.h"

static void put32(FILE *f, unsigned v) { fwrite(&v, 4, 1, f); }
static void put16(FILE *f, unsigned short v) { fwrite(&v, 2, 1, f); }

static tone_gen_t gen;

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    int secs = argc > 2 ? atoi(argv[2]) : 16;
    const unsigned rate = 48000, frames = rate * (unsigned)secs;
    int16_t *pcm = calloc(frames * 2, sizeof *pcm);
    static const char *files[TONE_COUNT] = {"cloches", "digital80", "synthe", "carillon", "bip"};
    int fail = 0;
    for (int id = 0; id < TONE_COUNT; id++) {
        memset(pcm, 0, frames * 4);
        tone_init(&gen, (uint8_t)id, rate);
        clock_t t0 = clock();
        for (unsigned i = 0; i < frames; i += 480)
            tone_render(&gen, pcm + 2 * i, 480, 1.0f);
        double cpu = (double)(clock() - t0) / CLOCKS_PER_SEC;
        double sum = 0;
        int peak = 0, clipped = 0;
        for (unsigned i = 0; i < frames * 2; i++) {
            int v = abs(pcm[i]);
            peak = v > peak ? v : peak;
            clipped += v >= 32767;
            sum += (double)pcm[i] * pcm[i];
        }
        double rms_db = 10 * log10(sum / (frames * 2) / (32768.0 * 32768.0) + 1e-12);
        double peak_db = 20 * log10(peak / 32768.0 + 1e-12);
        printf("%-18s crête %6.1f dBFS  efficace %6.1f dBFS  écrêtés %d  calcul %.2f %% du temps réel\n",
               tone_name((uint8_t)id), peak_db, rms_db, clipped, 100.0 * cpu / secs);
        if (peak_db > -0.5 || rms_db < -35 || clipped)
            fail = 1;

        char path[512];
        snprintf(path, sizeof path, "%s/%s.wav", dir, files[id]);
        FILE *f = fopen(path, "wb");
        if (!f)
            return 1;
        fwrite("RIFF", 1, 4, f); put32(f, 36 + frames * 4); fwrite("WAVEfmt ", 1, 8, f);
        put32(f, 16); put16(f, 1); put16(f, 2); put32(f, rate); put32(f, rate * 4); put16(f, 4); put16(f, 16);
        fwrite("data", 1, 4, f); put32(f, frames * 4);
        fwrite(pcm, 4, frames, f);
        fclose(f);
    }
    /* Signaux de changement de source : joués une fois. Doux (crête entre -20 et -8 dBFS), trois notes dans
     * l'ordre annoncé, et plus rien à entendre quand le poste les coupe (TONE_SWITCH_MS) : pas de clic. */
    static const char *sfiles[2] = {"source_montante", "source_descendante"};
    static const double notes[3] = {783.99, 987.77, 1174.66};
    for (int k = 0; k < 2; k++) {
        static const unsigned rates[3] = {48000, 32000, 24000};
        for (int ri = 0; ri < 3; ri++) {
            const unsigned sr = rates[ri], n = sr * 3;
            memset(pcm, 0, frames * 4);
            tone_init(&gen, (uint8_t)(TONE_SWITCH_UP + k), sr);
            for (unsigned i = 0; i < n; i += 480)
                tone_render(&gen, pcm + 2 * i, 480, 1.0f);
            int peak = 0, tail = 0;
            for (unsigned i = 0; i < n * 2; i++) {
                int v = abs(pcm[i]);
                peak = v > peak ? v : peak;
                if (i / 2 >= sr / 1000 * TONE_SWITCH_MS)
                    tail = v > tail ? v : tail;
            }
            double peak_db = 20 * log10(peak / 32768.0 + 1e-12), tail_db = 20 * log10(tail / 32768.0 + 1e-12);
            /* Quelle note est frappée à chacun des trois instants ? Celle dont l'énergie surgit : au moins
             * dix fois plus dans les 60 ms qui suivent que dans les 60 ms qui précèdent. -1 : aucune. */
            int order[3];
            for (int w = 0; w < 3; w++) {
                unsigned at = (unsigned)w * (sr * 170 / 1000), len = sr * 6 / 100;
                double best = 0;
                order[w] = -1;
                for (int f = 0; f < 3; f++) {
                    double e[2] = {0, 0}, ph = 2 * 3.14159265358979 * notes[f] / sr;
                    for (int side = 0; side < 2; side++) {
                        double re = 0, im = 0;
                        if (!side && at < len)
                            continue;       /* avant la première frappe : rien */
                        unsigned from = side ? at + sr / 500 : at - len;
                        for (unsigned i = 0; i < len; i++) {
                            re += pcm[2 * (from + i)] * cos(ph * i);
                            im += pcm[2 * (from + i)] * sin(ph * i);
                        }
                        e[side] = re * re + im * im;
                    }
                    if (e[1] > 1e6 && e[1] > 10 * e[0] && e[1] > best) {
                        best = e[1];
                        order[w] = f;
                    }
                }
            }
            int up = order[0] == 0 && order[1] == 1 && order[2] == 2, down = order[0] == 2 && order[1] == 1 && order[2] == 0;
            int stereo_same = 1;
            for (unsigned i = 0; i < n; i++)
                stereo_same &= pcm[2 * i] == pcm[2 * i + 1];
            int good = peak_db < -8 && peak_db > -20 && tail_db < -60 && (k == 0 ? up : down) && stereo_same;
            printf("%-18s à %u Hz : crête %6.1f dBFS, reste après %d ms %6.1f dBFS, notes %d %d %d, deux voies %s : %s\n",
                   sfiles[k], sr, peak_db, TONE_SWITCH_MS, tail_db, order[0], order[1], order[2], stereo_same ? "pareilles" : "différentes",
                   good ? "bon" : "À REVOIR");
            fail |= !good;
            if (sr != 48000)
                continue;
            char path[512];
            snprintf(path, sizeof path, "%s/%s.wav", dir, sfiles[k]);
            FILE *f = fopen(path, "wb");
            if (!f)
                return 1;
            fwrite("RIFF", 1, 4, f); put32(f, 36 + n * 4); fwrite("WAVEfmt ", 1, 8, f);
            put32(f, 16); put16(f, 1); put16(f, 2); put32(f, sr); put32(f, sr * 4); put16(f, 4); put16(f, 16);
            fwrite("data", 1, 4, f); put32(f, n * 4);
            fwrite(pcm, 4, n, f);
            fclose(f);
        }
    }
    free(pcm);
    printf(fail ? "NIVEAUX À REVOIR\n" : "OK\n");
    return fail;
}
