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
    free(pcm);
    printf(fail ? "NIVEAUX À REVOIR\n" : "OK\n");
    return fail;
}
