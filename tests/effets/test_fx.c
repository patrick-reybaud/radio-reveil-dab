/* Effets sur la radio (firmware/App/audio/fx.c), nourris comme le fait la tâche audio de la carte :
 * la bande reçoit le son décodé une demi-seconde en avance sur la tête, pas plus vite que l'émetteur
 * ne l'envoie quand on est au direct.
 *
 *   - au neutre, le son sort au bit près, et le moteur rend la main une fois la fenêtre fermée ;
 *   - la vitesse change la hauteur dans le rapport demandé, sans changer le niveau ;
 *   - à l'envers, la bande est relue en reculant ; au début de la bande, la lecture repart à l'endroit ;
 *   - une boucle se répète à l'identique, sans claquement au raccord ni à son lancement ;
 *   - sous le doigt, la tête suit la rotation du disque et se tait quand le doigt s'arrête ;
 *   - on ne dépasse pas le direct ; le retard pris en ralentissant se rattrape en accélérant ;
 *   - la pause arrête la tête et la relance ;
 *   - le mode Ambient ne sature pas, garde un niveau voisin de celui de la radio, et s'éteint proprement ;
 *   - les sauts de ±10 s, le retour au direct, la mise en service à l'endroit exact du tampon de sortie ;
 *   - après une coupe (retour au direct, saut dans la file différée), rien ne retourne avant elle ;
 *   - un écran qui ne donne plus de nouvelles du doigt n'emballe pas la tête ; sous le doigt, la tête
 *     ne va pas plus vite que le décodeur ne fournit ;
 *   - une coupure de réception donne du silence, puis la lecture reprend quand il y a de quoi tenir ;
 *   - rien ne déborde quand tout change au hasard, bande pleine, aux deux fréquences de sortie.
 *
 *   test_fx --wav <dossier> [source.wav]   écrit un extrait par effet, à écouter (source : un WAV
 *                                          16 bits à 48 kHz, sinon un air synthétique)
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fx.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) do { checks++; if (fabs((double)(a) - (double)(b)) > (tol)) { fails++; \
    printf("ÉCHEC ligne %d : %s = %.3f, attendu %.3f ± %.3f\n", __LINE__, #a, (double)(a), (double)(b), (double)(tol)); } } while (0)

static uint32_t FS = 48000;
#define AU 1920             /* trames par unité décodée (HE-AAC à 48 kHz) */

/* --- Sources ------------------------------------------------------------------------------- */

typedef void (*src_fn)(uint64_t i, int16_t *l, int16_t *r);

static void src_noise(uint64_t i, int16_t *l, int16_t *r)
{
    uint32_t h = (uint32_t)i * 2654435761u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    *l = (int16_t)((int32_t)(h & 0x3FFF) - 8192);
    *r = (int16_t)((int32_t)(h >> 16 & 0x3FFF) - 8192);
}

static double sine_hz = 1000;
static void src_sine(uint64_t i, int16_t *l, int16_t *r)
{
    *l = *r = (int16_t)lrint(10000.0 * sin(2 * M_PI * sine_hz * (double)i / FS));
}

/* Chaque trame porte son numéro : on sait d'où vient ce qui sort */
static void src_count(uint64_t i, int16_t *l, int16_t *r)
{
    *l = (int16_t)((int32_t)(i & 0x3FFF) - 8192);
    *r = (int16_t)((int32_t)(i >> 14 & 0x3FFF) - 8192);
}
static int64_t count_index(const int16_t *f)
{
    return (int64_t)(f[0] + 8192) | (int64_t)(f[1] + 8192) << 14;
}

/* Air synthétique pour l'écoute : accords tenus, notes piquées, un souffle rythmé */
static void src_tune(uint64_t i, int16_t *l, int16_t *r)
{
    static const double chords[4][3] = {{220.0, 261.63, 329.63}, {174.61, 220.0, 261.63},
                                        {196.0, 246.94, 293.66}, {164.81, 207.65, 246.94}};
    static const double melody[8] = {659.25, 587.33, 523.25, 587.33, 659.25, 783.99, 659.25, 493.88};
    double t = (double)i / FS, beat = t * 2.0;
    int bar = (int)(t / 2.0) % 4, note = (int)beat % 8;
    double s = 0, nt = beat - floor(beat);
    for (int k = 0; k < 3; k++)
        s += 0.12 * sin(2 * M_PI * chords[bar][k] * t) + 0.04 * sin(4 * M_PI * chords[bar][k] * t);
    double m = exp(-nt * 5.0) * (sin(2 * M_PI * melody[note] * t) + 0.3 * sin(6 * M_PI * melody[note] * t));
    uint32_t h = (uint32_t)i * 2654435761u;
    h ^= h >> 13;
    double hat = (nt > 0.5 && nt < 0.56) ? ((double)(h & 0xFFFF) / 32768.0 - 1.0) * 0.12 : 0;
    *l = (int16_t)lrint(20000.0 * (s + 0.30 * m + hat));
    *r = (int16_t)lrint(20000.0 * (s + 0.22 * m - hat));
}

static int16_t *wav_data;
static uint64_t wav_frames;
static void src_wav(uint64_t i, int16_t *l, int16_t *r)
{
    *l = wav_data[2 * (i % wav_frames)];
    *r = wav_data[2 * (i % wav_frames) + 1];
}

/* --- Banc : la tâche audio, en plus simple ------------------------------------------------- */

static src_fn src;
static uint64_t src_pos;        /* trames de la source déjà couchées sur la bande */
static uint64_t out_pos;        /* trames rendues depuis le début */
static bool live;               /* au direct : la source n'avance qu'au rythme de l'écoute */
static uint64_t broadcast0;     /* avance de l'émetteur sur l'écoute au départ */
static bool reception = true;

static void put(uint32_t n)
{
    static int16_t b[AU * 2];
    while (n) {
        uint32_t k = n < AU ? n : AU;
        for (uint32_t i = 0; i < k; i++)
            src(src_pos + i, &b[2 * i], &b[2 * i + 1]);
        fx_tape_write(b, k);
        src_pos += k;
        n -= k;
    }
}

static uint64_t waiting(void)   /* trames reçues, pas encore décodées */
{
    if (!live)
        return 1u << 30;
    uint64_t sent = broadcast0 + out_pos;
    return sent > src_pos ? sent - src_pos : 0;
}

static void feed(void)
{
    static uint64_t stalled;    /* ce que l'émetteur a envoyé pendant une coupure est perdu */
    if (!reception) {
        if (live) {
            uint64_t sent = broadcast0 + out_pos;
            stalled = sent > src_pos ? sent - src_pos : 0;
        }
        fx_set_reserve(0);
        return;
    }
    if (stalled) {
        broadcast0 -= stalled < broadcast0 ? stalled : broadcast0;
        stalled = 0;
    }
    while (fx_ahead() < FS / 2 && waiting() >= AU)
        put(AU);
    uint64_t q = waiting();
    fx_set_reserve(q > (1u << 30) ? 1u << 30 : (uint32_t)q);
}

/* Départ : `history` trames déjà sur la bande et entendues, moteur en service */
static void start(src_fn s, uint32_t history, bool is_live)
{
    fx_init();
    fx_tape_reset(FS);
    src = s;
    src_pos = out_pos = 0;
    live = is_live;
    reception = true;
    broadcast0 = history + (uint64_t)FS * FX_LIVE_MS / 1000;
    put(history);
    fx_open(true);
    fx_set_hold(false);
    fx_engage(0);
}

static int16_t scratch_buf[256 * 2];
/* Rend `frames` trames ; `out` peut être NULL */
static void run(int16_t *out, uint32_t frames)
{
    while (frames) {
        uint32_t k = frames < 256 ? frames : 256;
        feed();
        fx_render(out ? out : scratch_buf, k);
        if (out)
            out += 2 * k;
        out_pos += k;
        frames -= k;
    }
}

static double rms(const int16_t *b, uint32_t frames, int ch)
{
    double s = 0;
    for (uint32_t i = 0; i < frames; i++)
        s += (double)b[2 * i + ch] * b[2 * i + ch];
    return sqrt(s / frames);
}

static int peak(const int16_t *b, uint32_t frames)
{
    int p = 0;
    for (uint32_t i = 0; i < 2 * frames; i++)
        if (abs(b[i]) > p)
            p = abs(b[i]);
    return p;
}

static double freq(const int16_t *b, uint32_t frames)
{
    uint32_t n = 0;
    for (uint32_t i = 1; i < frames; i++)
        if (b[2 * i - 2] < 0 && b[2 * i] >= 0)
            n++;
    return (double)n * FS / frames;
}

static int max_step(const int16_t *b, uint32_t frames)
{
    int m = 0;
    for (uint32_t i = 1; i < frames; i++)
        if (abs(b[2 * i] - b[2 * i - 2]) > m)
            m = abs(b[2 * i] - b[2 * i - 2]);
    return m;
}

/* La voie gauche de src_count est une dent de scie : compte les trames où elle ne varie pas d'un pas
 * compris entre lo et hi, hors du voisinage de ses retombées (l'interpolation y passe par des valeurs
 * intermédiaires). */
static int saw_bad(const int16_t *b, uint32_t frames, int lo, int hi)
{
    int bad = 0;
    for (uint32_t i = 2; i + 2 < frames; i++) {
        bool edge = false;
        for (uint32_t k = i - 1; k <= i + 2; k++)
            edge |= abs(b[2 * k] - b[2 * k - 2]) > 2000;
        int d = b[2 * i] - b[2 * i - 2];
        bad += !edge && (d < lo || d > hi);
    }
    return bad;
}

#define SEC(s) ((uint32_t)((s) * FS))
static int16_t out[48000 * 2 * 12];

/* --- Essais -------------------------------------------------------------------------------- */

static void t_neutre(void)
{
    start(src_noise, 0, false);
    run(out, SEC(5));
    int bad = 0;
    for (uint32_t i = 0; i < SEC(5); i++) {
        int16_t l, r;
        src_noise(i, &l, &r);
        bad += out[2 * i] != l || out[2 * i + 1] != r;
    }
    CHECK(bad == 0);
    fx_status_t st;
    fx_get(&st);
    CHECK(st.engaged && st.speed_now == 1000 && !st.at_live);
    CHECK(fx_neutral() && fx_wanted() && fx_steady());
    fx_open(false);
    CHECK(!fx_wanted());            /* fenêtre fermée, rien de réglé : le moteur rend la main */
}

static void t_vitesse(void)
{
    static const uint16_t speeds[] = {500, 800, 1500, 2000};
    for (unsigned k = 0; k < 4; k++) {
        sine_hz = 1000;
        start(src_sine, SEC(2), false);
        fx_set_speed(speeds[k]);
        run(NULL, SEC(1));
        run(out, SEC(2));
        NEAR(freq(out, SEC(2)), speeds[k], speeds[k] * 0.005);
        NEAR(rms(out, SEC(2), 0), 10000 / sqrt(2), 150);
        CHECK(peak(out, SEC(2)) < 10300);
        fx_status_t st;
        fx_get(&st);
        NEAR(st.speed_now, speeds[k], 2);
        CHECK(!fx_steady());
    }
    /* Retour à la vitesse normale : de nouveau la bande au bit près, puis le moteur rend la main */
    start(src_count, SEC(2), false);
    fx_set_speed(700);
    run(NULL, SEC(1));
    fx_set_speed(1000);
    fx_open(false);
    CHECK(fx_wanted());             /* la tête n'a pas encore repris sa vitesse */
    run(NULL, SEC(1));
    CHECK(!fx_wanted());
    run(out, SEC(1));
    int bad = 0;
    for (uint32_t i = 1; i < SEC(1); i++)
        bad += count_index(&out[2 * i]) != count_index(&out[2 * i - 2]) + 1;
    CHECK(bad == 0);
}

/* Aucun passage d'un réglage à l'autre ne claque : la pente du son reste celle d'un son pur */
static void t_transitions(void)
{
    sine_hz = 440.3;
    const int slope = (int)(10000 * 2 * M_PI * sine_hz / FS);
    start(src_sine, SEC(8), true);
    uint32_t n = 0;
    run(out, SEC(0.5)), n += SEC(0.5);
    fx_set_speed(600);
    run(out + n * 2, SEC(1)), n += SEC(1);
    fx_set_speed(1000);                 /* retour à ×1 : la tête se recale sur les trames */
    run(out + n * 2, SEC(1)), n += SEC(1);
    fx_set_reverse(true);               /* la vitesse passe par zéro */
    run(out + n * 2, SEC(1)), n += SEC(1);
    fx_set_reverse(false);
    run(out + n * 2, SEC(1)), n += SEC(1);
    fx_set_speed(1700);                 /* retenue au direct, puis relâchée */
    run(out + n * 2, SEC(2)), n += SEC(2);
    fx_set_speed(1000);
    run(out + n * 2, SEC(1)), n += SEC(1);
    CHECK(max_step(out, n) < 2 * slope);
    CHECK(peak(out, n) < 10400);
    /* Ambient allumé puis éteint : fondus, pas de marche */
    fx_set_depth(50);
    fx_set_ambient(true);
    run(out, SEC(2));
    fx_set_ambient(false);
    run(out + SEC(2) * 2, SEC(1.5));
    CHECK(max_step(out, SEC(3.5)) < 3 * slope);
    fx_open(false);
    CHECK(!fx_wanted());
}

static void t_envers(void)
{
    start(src_count, SEC(10), false);
    fx_set_reverse(true);
    run(NULL, SEC(1));
    run(out, SEC(2));
    /* la voie gauche porte le numéro de trame modulo 16384 : elle descend d'un cran par trame */
    CHECK(saw_bad(out, SEC(2), -2, 0) == 0);
    int bad = 0;
    fx_status_t st;
    fx_get(&st);
    uint32_t ends0 = st.ends;
    CHECK(st.reverse);
    NEAR(st.speed_now, 1000, 2);
    NEAR(st.behind_ms, 7000, 200);
    /* jusqu'au début de la bande : la lecture repart à l'endroit, d'elle-même */
    run(NULL, SEC(8));
    fx_get(&st);
    CHECK(!st.reverse && st.ends == ends0 + 1);
    run(out, SEC(1));
    bad = 0;
    for (uint32_t i = 1; i < SEC(1); i++)
        bad += count_index(&out[2 * i]) != count_index(&out[2 * i - 2]) + 1;
    CHECK(bad == 0);
    CHECK(count_index(out) < SEC(1.5));
}

static void t_boucle(void)
{
    sine_hz = 440.3;
    const int slope = (int)(10000 * 2 * M_PI * sine_hz / FS);      /* pente la plus forte du son pur */
    start(src_sine, SEC(5), false);
    run(out, SEC(0.5));
    fx_set_loop(1000);
    run(out + SEC(0.5) * 2, SEC(3.5));
    fx_status_t st;
    fx_get(&st);
    uint32_t ends0 = st.ends;
    CHECK(st.loop_ms == 1000);
    CHECK(max_step(out, SEC(4)) < 2 * slope);       /* ni au lancement, ni aux raccords */
    int diff = 0;
    for (uint32_t i = SEC(1.6); i < SEC(3); i++)
        if (abs(out[2 * i] - out[2 * (i + SEC(1))]) > diff)
            diff = abs(out[2 * i] - out[2 * (i + SEC(1))]);
    CHECK(diff <= 1);                               /* chaque tour est le même */
    CHECK(rms(out + SEC(2) * 2, SEC(1), 0) > 6500);
    CHECK(!fx_steady());
    uint32_t ahead = fx_ahead();
    run(NULL, SEC(4));
    CHECK(fx_ahead() < ahead + SEC(1.1) && src_pos < SEC(5) + SEC(2));   /* la bande n'avance plus */

    fx_set_loop(250);                               /* plus courte, à la volée : même fin */
    run(out, SEC(2));
    fx_get(&st);
    CHECK(st.loop_ms == 250);
    CHECK(max_step(out, SEC(2)) < 2 * slope);
    diff = 0;
    for (uint32_t i = SEC(0.5); i < SEC(1.5); i++)
        if (abs(out[2 * i] - out[2 * (i + SEC(0.25))]) > diff)
            diff = abs(out[2 * i] - out[2 * (i + SEC(0.25))]);
    CHECK(diff <= 1);

    fx_set_reverse(true);                           /* une boucle se lit aussi à l'envers */
    run(NULL, SEC(1));
    run(out, SEC(1));
    CHECK(max_step(out, SEC(1)) < 2 * slope);
    CHECK(rms(out, SEC(1), 0) > 6000);
    fx_get(&st);
    CHECK(st.reverse && st.ends == ends0);          /* elle tourne en rond : pas de début de bande */
    fx_set_reverse(false);

    fx_set_loop(0);                                 /* relâchée : la bande reprend après la boucle */
    run(out, SEC(2));
    CHECK(max_step(out, SEC(2)) < 2 * slope);
    NEAR(freq(out + SEC(1) * 2, SEC(1)), sine_hz, 2);
    fx_open(false);
    CHECK(!fx_wanted());

    /* Bande trop courte pour la longueur demandée : la boucle prend ce qu'il y a */
    start(src_sine, SEC(0.5), false);
    run(NULL, SEC(0.1));
    fx_set_loop(4000);
    run(NULL, SEC(0.5));
    fx_get(&st);
    CHECK(st.loop_ms > 400 && st.loop_ms < 700);
    /* Bande vide : pas de boucle du tout */
    fx_init();
    fx_tape_reset(FS);
    fx_engage(0);
    fx_set_loop(1000);
    fx_render(out, 256);
    fx_get(&st);
    CHECK(st.loop_ms == 0 && fx_neutral());
}

/* Fait tourner le disque de `turns` tours en `seconds`, le tactile étant lu toutes les 10 ms */
static void spin(double turns, double seconds, int16_t *o)
{
    int steps = (int)(seconds * 100);
    double per = turns * FX_TURN_UNITS / steps, acc = 0;
    for (int i = 0; i < steps; i++) {
        acc += per;
        int32_t d = (int32_t)lrint(acc);
        acc -= d;
        fx_scratch(true, d, 10);
        run(o ? o + (size_t)i * (FS / 100) * 2 : NULL, FS / 100);
    }
}

static void t_scratch(void)
{
    start(src_count, SEC(12), false);
    run(NULL, SEC(0.5));
    fx_status_t st;
    /* doigt posé, immobile : la tête s'arrête et le son s'éteint */
    fx_scratch(true, 0, 0);
    spin(0, 0.5, NULL);
    spin(0, 0.2, out);
    fx_get(&st);
    CHECK(st.scratching && st.speed_now < 10);
    CHECK(peak(out, SEC(0.2)) < 60);
    uint32_t b0 = st.behind_ms;
    /* un tour en arrière en 1,8 s : la tête recule d'un tour, à la vitesse de la lecture */
    spin(-0.5, 0.9, NULL);
    fx_get(&st);
    NEAR(st.speed_now, 1000, 60);
    spin(-0.5, 0.9, NULL);
    spin(0, 0.4, NULL);
    fx_get(&st);
    NEAR((double)b0 - st.behind_ms, FX_TURN_MS, 20);
    CHECK(st.speed_now < 10);
    /* deux tours en avant en 1,8 s : deux fois plus vite */
    b0 = st.behind_ms;
    spin(1.0, 0.9, out);
    fx_get(&st);
    NEAR(st.speed_now, 2000, 120);
    spin(1.0, 0.9, out);
    spin(0, 0.4, NULL);
    fx_get(&st);
    NEAR((double)st.behind_ms - b0, 2 * FX_TURN_MS, 30);
    /* le son suit sans trou : la voie gauche avance de deux crans par trame */
    int bad = 0;
    CHECK(saw_bad(out + SEC(0.3) * 2, SEC(0.5), 0, 4) == 0);
    /* doigt levé : la lecture reprend à la vitesse normale */
    fx_scratch(false, 0, 0);
    run(NULL, SEC(1));
    fx_get(&st);
    CHECK(!st.scratching && st.speed_now == 1000);
    fx_open(false);
    CHECK(!fx_wanted());
    /* L'écran ne donne plus de nouvelles du doigt (sa tâche n'a pas la main) alors que le disque
     * tournait vite : au bout de 0,2 s la tête ne suit plus cette vitesse périmée */
    start(src_count, SEC(12), false);
    run(NULL, SEC(0.5));
    fx_scratch(true, 0, 0);
    spin(2.0, 0.5, NULL);
    fx_get(&st);
    CHECK(st.speed_now > 5000);
    run(NULL, SEC(0.6));                            /* plus aucun appel de fx_scratch */
    fx_get(&st);
    CHECK(st.speed_now < 300);
    fx_scratch(false, 0, 0);
    run(NULL, SEC(1));
    /* Sous le doigt, plus vite que le décodeur ne fournit : la tête ne vide pas la bande, elle
     * reste à sa portée, et le son ne se hache pas */
    start(src_noise, SEC(12), false);
    run(NULL, SEC(0.5));
    fx_scratch(true, 0, 0);
    {
        static int16_t au[AU * 2];
        int silent = 0;
        for (int step = 0; step < 150; step++) {    /* 1,5 s à 8 tours par seconde demandés */
            fx_scratch(true, FX_TURN_UNITS * 8 / 100, 10);
            for (int k = 0; k < 2; k++) {
                /* le décodeur ne fournit que deux fois la vitesse de lecture */
                if (k == 0 && fx_ahead() < FS / 2) {
                    for (uint32_t i = 0; i < AU; i++)
                        src_noise(src_pos + i, &au[2 * i], &au[2 * i + 1]);
                    fx_tape_write(au, AU);
                    src_pos += AU;
                }
                fx_set_reserve(FS * 30);
                fx_render(out, 240);
                out_pos += 240;
                if (step > 20)
                    for (uint32_t i = 0; i < 240; i++)
                        silent += out[2 * i] == 0 && out[2 * i + 1] == 0;
            }
        }
        CHECK(silent < 50);
        fx_get(&st);
        CHECK(st.speed_now >= 900 && st.speed_now <= 8000);
    }
    fx_scratch(false, 0, 0);
    /* en avant, plus vite que le direct : le disque glisse sous le doigt, la tête suit le direct ;
     * doigt arrêté, elle s'arrête aussitôt, sans rattraper ce qu'il a demandé en trop */
    start(src_count, SEC(5), true);
    run(NULL, SEC(0.5));
    fx_scratch(true, 0, 0);
    spin(6.0, 1.0, NULL);
    fx_get(&st);
    CHECK(st.at_live);
    NEAR(st.speed_now, 1000, 80);
    CHECK(fx_ahead() + waiting() < SEC(0.7));
    spin(0, 0.4, NULL);
    fx_get(&st);
    CHECK(st.speed_now < 30);
    fx_scratch(false, 0, 0);
    run(NULL, SEC(3));
    run(out, SEC(1));
    fx_get(&st);
    CHECK(st.speed_now == 1000);
    bad = 0;
    for (uint32_t i = 1; i < SEC(1); i++)
        bad += count_index(&out[2 * i]) != count_index(&out[2 * i - 2]) + 1;
    CHECK(bad == 0);
}

static void t_direct(void)
{
    /* Au direct, ×2 : la tête ne peut pas aller plus vite que l'émetteur */
    start(src_count, SEC(3), true);
    run(NULL, SEC(1));
    fx_set_speed(2000);
    run(NULL, SEC(4));
    run(out, SEC(1));
    fx_status_t st;
    fx_get(&st);
    CHECK(st.at_live);
    NEAR(st.speed_now, 1000, 3);
    int silent = 0;
    for (uint32_t i = 0; i < SEC(1); i++)
        silent += out[2 * i] == 0 && out[2 * i + 1] == 0;
    CHECK(silent < 4);                              /* pas de trou : elle suit, sans à-coups */
    uint64_t sent = broadcast0 + out_pos;
    CHECK((uint64_t)count_index(&out[2 * (SEC(1) - 1)]) < sent);
    /* ×0,5 pendant 4 s : 2 s de retard ; ×2 les rattrape en 2 s, puis de nouveau le direct */
    fx_set_speed(500);
    run(NULL, SEC(4));
    fx_get(&st);
    CHECK(!st.at_live);
    uint64_t late = broadcast0 + out_pos - (uint64_t)count_index(&out[0]);
    (void)late;
    fx_set_speed(2000);
    run(NULL, SEC(1));
    fx_get(&st);
    CHECK(!st.at_live);
    NEAR(st.speed_now, 2000, 5);
    run(NULL, SEC(3));
    fx_get(&st);
    CHECK(st.at_live);
    NEAR(st.speed_now, 1000, 3);
}

static void t_pause(void)
{
    sine_hz = 1000;
    start(src_sine, SEC(2), true);
    run(NULL, SEC(1));
    fx_set_hold(true);
    run(out, SEC(1.5));
    CHECK(peak(out + SEC(1.2) * 2, SEC(0.3)) < 30);
    CHECK(max_step(out, SEC(1.5)) < 2 * 1310);       /* elle freine, elle ne s'arrête pas net */
    fx_status_t st;
    fx_get(&st);
    CHECK(st.speed_now == 0);
    uint64_t at = src_pos;
    run(NULL, SEC(3));
    CHECK(src_pos <= at + AU);                      /* rien n'est plus décodé : le retard s'accumule */
    fx_open(false);
    CHECK(!fx_wanted());                            /* à l'arrêt, sans effet : la pause ordinaire reprend la main */
    fx_open(true);
    fx_set_hold(false);
    run(NULL, SEC(1));
    run(out, SEC(1));
    NEAR(freq(out, SEC(1)), 1000, 2);
    NEAR(rms(out, SEC(1), 0), 10000 / sqrt(2), 100);
    /* mise en service pendant une pause : pas un bruit */
    start(src_sine, SEC(2), true);
    fx_set_hold(true);
    fx_engage(0);
    run(out, SEC(0.5));
    CHECK(peak(out, SEC(0.5)) == 0);
}

static void t_ambient(void)
{
    static const uint8_t depths[] = {0, 60, 100};
    for (unsigned k = 0; k < 3; k++) {
        start(src_tune, SEC(12), true);
        run(out, SEC(2));
        double ref = rms(out, SEC(2), 0);
        fx_set_depth(depths[k]);
        fx_set_ambient(true);
        run(NULL, SEC(6));
        run(out, SEC(10));
        double level = 20 * log10(rms(out, SEC(10), 0) / ref);
        printf("  Ambient, profondeur %3u : niveau %+.1f dB, crête %d\n", depths[k], level, peak(out, SEC(10)));
        CHECK(level > -8 && level < 2);
        CHECK(peak(out, SEC(10)) < 32767);
        int same = 0;
        for (uint32_t i = 0; i < SEC(10); i++)
            same += out[2 * i] == out[2 * i + 1];
        CHECK(same < (int)SEC(1));                  /* deux voies différentes */
        CHECK(fx_steady());                         /* la tête suit le direct : l'horloge reste réglée */
        fx_status_t st;
        fx_get(&st);
        CHECK(st.ambient && st.depth == depths[k] && st.speed_now == 1000);
    }
    /* Éteint : fondu, puis la bande au bit près et le moteur rend la main */
    start(src_count, SEC(12), true);
    fx_set_ambient(true);
    run(NULL, SEC(3));
    fx_set_ambient(false);
    fx_open(false);
    CHECK(fx_wanted());
    run(NULL, SEC(1));
    CHECK(!fx_wanted());
    run(out, SEC(1));
    int bad = 0;
    for (uint32_t i = 1; i < SEC(1); i++)
        bad += count_index(&out[2 * i]) != count_index(&out[2 * i - 2]) + 1;
    CHECK(bad == 0);
    /* Sur une boucle : le paysage se fige, la bande n'avance plus */
    start(src_tune, SEC(12), true);
    fx_set_loop(2000);
    fx_set_ambient(true);
    fx_set_depth(100);
    run(NULL, SEC(4));
    uint64_t at = src_pos;
    run(out, SEC(6));
    CHECK(src_pos == at);
    CHECK(rms(out, SEC(6), 0) > 500);
    /* Sur une boucle d'un quart de seconde, plus courte qu'un grain : les grains y tournent */
    start(src_tune, SEC(12), true);
    run(out, SEC(1));
    double plain = rms(out, SEC(1), 0);
    fx_set_loop(250);
    fx_set_ambient(true);
    fx_set_depth(100);
    run(NULL, SEC(4));
    run(out, SEC(4));
    CHECK(rms(out, SEC(4), 0) > plain / 4);
    CHECK(peak(out, SEC(4)) < 32767);
    fx_set_loop(1000);                              /* la boucle change sous les grains */
    run(out, SEC(2));
    fx_set_loop(0);
    run(out, SEC(2));
    CHECK(peak(out, SEC(2)) < 32767);
    /* Bande presque vide : pas de grain, pas de casse */
    start(src_tune, 0, true);
    fx_set_ambient(true);
    run(out, SEC(3));
    CHECK(peak(out, SEC(3)) < 32767);
    /* Son à pleine échelle : l'écrêtage doux tient */
    start(src_noise, SEC(12), true);
    fx_set_depth(100);
    fx_set_ambient(true);
    run(out, SEC(8));
    CHECK(peak(out, SEC(8)) < 32767);
}

static void t_sauts(void)
{
    start(src_count, SEC(15), false);
    run(out, SEC(1));
    int64_t here = count_index(&out[2 * (SEC(1) - 1)]);
    CHECK(fx_jump(-(int32_t)SEC(10)) == 0);
    run(out, SEC(0.5));
    NEAR(count_index(&out[2 * (SEC(0.5) - 1)]), here - (int64_t)SEC(9.5), 2);
    CHECK(max_step(out + 2, 400) < 400);            /* pas de claquement au saut */
    /* en avant, plus loin que la bande : le reste est rendu à l'appelant, qui saute dans la file */
    uint32_t ahead = fx_ahead();
    int32_t rest = fx_jump((int32_t)SEC(30));
    NEAR(rest, (double)SEC(30) - ahead, 4);
    /* en arrière, plus loin que le début */
    rest = fx_jump(-(int32_t)SEC(60));
    CHECK(rest < 0 && rest > -(int32_t)SEC(60));
    /* un saut abandonne la boucle */
    run(NULL, SEC(3));
    fx_set_loop(500);
    run(NULL, SEC(1));
    fx_jump(-(int32_t)SEC(1));
    fx_status_t st;
    fx_get(&st);
    CHECK(st.loop_ms == 0);

    /* Retour au direct : la tête va au bout, attend d'avoir de quoi tenir, puis lit la suite */
    start(src_count, SEC(15), true);
    fx_set_reverse(true);
    run(NULL, SEC(5));
    src_pos = broadcast0 + out_pos;         /* la file différée saute au direct, elle aussi */
    fx_tape_cut();
    uint64_t head = src_pos;
    run(out, SEC(2));
    fx_get(&st);
    CHECK(!st.reverse && st.speed_now == 1000);
    int silent = 0;
    for (uint32_t i = 0; i < SEC(2); i++)
        silent += out[2 * i] == 0 && out[2 * i + 1] == 0;
    CHECK(silent > (int)SEC(0.4) && silent < (int)SEC(0.8));
    /* elle a attendu 0,6 s d'avance, puis lu la suite depuis le bout de la bande */
    NEAR(count_index(&out[2 * (SEC(2) - 1)]), (double)head + SEC(1.4), 2000);
    CHECK(max_step(out, 600) < 400);                /* la coupure elle-même ne claque pas */
    /* La bande est coupée là : ce qui précède le retour au direct n'est plus dans la continuité de
     * l'écoute. Un saut en arrière s'arrête à la coupe et rend le reste, pour la file différée ;
     * la lecture à l'envers et le scratch s'y arrêtent aussi. */
    fx_get(&st);
    NEAR(st.behind_ms, 1400, 60);
    int32_t back = fx_jump(-(int32_t)SEC(10));
    NEAR(back, -(double)SEC(8.6), 3000);
    run(NULL, 4800);                                /* le temps que le saut finisse de s'adoucir */
    run(out, 256);
    NEAR(count_index(&out[2 * 255]), (double)head + 4800, 600);
    run(NULL, SEC(2));
    fx_set_reverse(true);
    uint32_t ends = st.ends;
    run(NULL, SEC(4));
    fx_get(&st);
    CHECK(!st.reverse && st.ends == ends + 1);
    run(out, SEC(0.5));
    CHECK(count_index(out) >= (int64_t)head);
    fx_scratch(true, 0, 0);
    spin(-3.0, 1.5, NULL);
    spin(0, 0.3, NULL);
    fx_scratch(false, 0, 0);
    run(NULL, SEC(1));
    run(out, 256);
    CHECK(count_index(out) >= (int64_t)head);
    /* une boucle demandée juste après une coupe ne prend que ce qui la suit */
    src_pos = broadcast0 + out_pos;
    fx_tape_cut();
    run(NULL, SEC(1.5));
    fx_set_loop(4000);
    run(out, SEC(1));
    fx_get(&st);
    CHECK(st.loop_ms > 300 && st.loop_ms < 1000);
    int before = 0;
    for (uint32_t i = 0; i < SEC(1); i++)
        before += count_index(&out[2 * i]) < (int64_t)src_pos - (int64_t)SEC(2.5);
    CHECK(before == 0);
    fx_set_loop(0);

    /* Mise en service : la tête reprend à l'endroit exact où le tampon de sortie s'arrêtait */
    fx_init();
    fx_tape_reset(FS);
    src = src_count;
    src_pos = out_pos = 0;
    live = false;
    put(SEC(2));
    fx_open(true);
    fx_engage(2400);
    run(out, 256);
    CHECK(count_index(out) == SEC(2) - 2400);
    /* Sortie : ce qui est décodé devant la tête part tel quel vers le tampon de sortie */
    uint32_t n = fx_drain(out, 1024);
    CHECK(n == 1024 && count_index(out) == SEC(2) - 2400 + 256);
    while (fx_drain(out, 1024))
        ;
    CHECK(fx_ahead() == 0);
    /* Pause ordinaire : ce qui n'a pas été entendu sort de la bande et sera décodé de nouveau */
    fx_tape_rewind(AU);
    put(AU);
    fx_engage(AU);
    int64_t expect = (int64_t)src_pos - AU;
    run(out, 256);
    CHECK(count_index(out) == expect);
}

static void t_coupure(void)
{
    start(src_noise, SEC(3), true);
    run(NULL, SEC(1));
    reception = false;
    run(out, SEC(2));
    CHECK(peak(out + SEC(1) * 2, SEC(1)) == 0);     /* plus rien à lire : silence */
    reception = true;
    run(out, SEC(3));
    uint32_t first = 0;
    while (first < SEC(3) && out[2 * first] == 0 && out[2 * first + 1] == 0)
        first++;
    /* la lecture ne reprend qu'avec 0,6 s d'avance, et ne s'interrompt plus */
    CHECK(first > SEC(0.4) && first < SEC(1.0));
    int silent = 0;
    for (uint32_t i = first; i < SEC(3); i++)
        silent += out[2 * i] == 0 && out[2 * i + 1] == 0;
    CHECK(silent < 4);
    CHECK(fx_steady());
}

static uint32_t lcg = 12345;
static uint32_t rnd(uint32_t n)
{
    lcg = lcg * 1664525u + 1013904223u;
    return (lcg >> 8) % n;
}

static void t_hasard(uint32_t fs)
{
    FS = fs;
    start(src_tune, SEC(1), true);
    uint32_t total = SEC(150);                      /* la bande fait plus de deux tours */
    int pk = 0;
    bool touch = false;
    while (out_pos < total) {
        switch (rnd(14)) {
        case 0: fx_set_speed((uint16_t)(400 + rnd(1800))); break;
        case 1: fx_set_reverse(rnd(2)); break;
        case 2: fx_set_loop((uint16_t)rnd(9000)); break;
        case 3: fx_set_loop(0); break;
        case 4: fx_set_ambient(rnd(2)); break;
        case 5: fx_set_depth((uint8_t)rnd(120)); break;
        case 6: touch = rnd(2); break;
        case 7: fx_set_hold(rnd(3) == 0); break;
        case 8: fx_jump((int32_t)rnd(SEC(40)) - (int32_t)SEC(20)); break;
        case 9: if (rnd(4) == 0) fx_tape_cut(); break;
        case 10: reception = rnd(5) != 0; break;
        case 11: fx_reset(); break;
        case 12: if (rnd(6) == 0) fx_tape_rewind(rnd(SEC(1))); break;
        case 13: fx_open(rnd(2)); break;
        }
        uint32_t n = 1 + rnd(1024);
        if (touch)
            fx_scratch(true, (int32_t)rnd(3000) - 1500, 10);
        else
            fx_scratch(false, 0, 0);
        feed();
        fx_render(out, n);
        out_pos += n;
        for (uint32_t i = 0; i < 2 * n; i++)
            if (abs(out[i]) > pk)
                pk = abs(out[i]);
        fx_status_t st;
        fx_get(&st);
        CHECK(st.angle < FX_TURN_UNITS && st.speed_now <= 8001);
        (void)fx_wanted();
        (void)fx_steady();
    }
    CHECK(pk <= 32767);
    /* Tout au neutre : le moteur finit toujours par rendre la main */
    fx_reset();
    fx_scratch(false, 0, 0);
    fx_set_hold(false);
    fx_open(false);
    reception = true;
    run(NULL, SEC(3));
    CHECK(!fx_wanted());
    FS = 48000;
}

/* --- Extraits à écouter -------------------------------------------------------------------- */

static void wav_write(const char *dir, const char *name, const int16_t *pcm, uint32_t frames)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s.wav", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        perror(path);
        return;
    }
    uint32_t bytes = frames * 4, riff = 36 + bytes, fmt = 16, sr = FS, br = FS * 4;
    uint16_t pcm_tag = 1, ch = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&fmt, 4, 1, f);
    fwrite(&pcm_tag, 2, 1, f), fwrite(&ch, 2, 1, f), fwrite(&sr, 4, 1, f), fwrite(&br, 4, 1, f);
    fwrite(&align, 2, 1, f), fwrite(&bits, 2, 1, f), fwrite("data", 1, 4, f), fwrite(&bytes, 4, 1, f);
    fwrite(pcm, 4, frames, f);
    fclose(f);
    printf("  %s\n", path);
}

static bool wav_read(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    uint8_t h[12];
    uint16_t ch = 0, bits = 0;
    uint32_t sr = 0;
    bool ok = fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4);
    while (ok) {
        uint8_t c[8];
        if (fread(c, 1, 8, f) != 8)
            break;
        uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t b[16];
            if (len < 16 || fread(b, 1, 16, f) != 16)
                break;
            ch = (uint16_t)(b[2] | b[3] << 8);
            sr = b[4] | b[5] << 8 | b[6] << 16 | (uint32_t)b[7] << 24;
            bits = (uint16_t)(b[14] | b[15] << 8);
            fseek(f, (long)(len - 16 + (len & 1)), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            if (bits != 16 || sr != 48000 || (ch != 1 && ch != 2))
                break;
            uint64_t n = len / (2u * ch);
            if (n > 48000u * 120)
                n = 48000u * 120;
            int16_t *raw = malloc(n * 2 * ch);
            wav_data = malloc(n * 4);
            n = fread(raw, 2u * ch, n, f);
            for (uint64_t i = 0; i < n; i++) {
                wav_data[2 * i] = raw[i * ch];
                wav_data[2 * i + 1] = raw[i * ch + ch - 1];
            }
            free(raw);
            wav_frames = n;
            break;
        } else {
            fseek(f, (long)(len + (len & 1)), SEEK_CUR);
        }
    }
    fclose(f);
    return wav_frames > 48000;
}

static void extraits(const char *dir, src_fn s)
{
    printf("Extraits :\n");
    start(s, SEC(12), true);
    run(out, SEC(8));
    wav_write(dir, "0_radio", out, SEC(8));

    start(s, SEC(12), true);
    run(out, SEC(2));
    fx_set_speed(700);
    run(out + SEC(2) * 2, SEC(4));
    fx_set_speed(1500);
    run(out + SEC(6) * 2, SEC(4));
    wav_write(dir, "1_vitesse_0,7_puis_1,5", out, SEC(10));

    start(s, SEC(12), true);
    run(out, SEC(2));
    fx_set_reverse(true);
    run(out + SEC(2) * 2, SEC(5));
    fx_set_reverse(false);
    run(out + SEC(7) * 2, SEC(3));
    wav_write(dir, "2_envers", out, SEC(10));

    start(s, SEC(12), true);
    run(out, SEC(2));
    fx_set_loop(1000);
    run(out + SEC(2) * 2, SEC(3));
    fx_set_loop(500);
    run(out + SEC(5) * 2, SEC(2));
    fx_set_loop(250);
    run(out + SEC(7) * 2, SEC(1));
    fx_set_loop(0);
    run(out + SEC(8) * 2, SEC(2));
    wav_write(dir, "3_boucle_1s_0,5s_0,25s", out, SEC(10));

    start(s, SEC(12), true);
    run(out, SEC(2));
    fx_scratch(true, 0, 0);
    int16_t *o = out + SEC(2) * 2;
    for (int k = 0; k < 6; k++) {
        spin(-0.18, 0.2, o), o += SEC(0.2) * 2;
        spin(0.18, 0.15, o), o += SEC(0.15) * 2;
        spin(0, 0.15, o), o += SEC(0.15) * 2;
    }
    spin(-1.0, 1.0, o), o += SEC(1.0) * 2;
    spin(1.5, 0.8, o), o += SEC(0.8) * 2;
    fx_scratch(false, 0, 0);
    run(o, SEC(2));
    o += SEC(2) * 2;
    wav_write(dir, "4_scratch", out, (uint32_t)((o - out) / 2));

    static const uint8_t depths[] = {30, 60, 100};
    for (int k = 0; k < 3; k++) {
        char name[32];
        start(s, SEC(12), true);
        run(out, SEC(1));
        fx_set_depth(depths[k]);
        fx_set_ambient(true);
        run(out + SEC(1) * 2, SEC(11));
        snprintf(name, sizeof name, "5_ambient_%u", depths[k]);
        wav_write(dir, name, out, SEC(12));
    }

    start(s, SEC(12), true);
    run(out, SEC(1));
    sine_hz = 0;
    fx_set_hold(true);
    run(out + SEC(1) * 2, SEC(1.5));
    fx_set_hold(false);
    run(out + SEC(2.5) * 2, SEC(2.5));
    wav_write(dir, "6_pause_et_reprise", out, SEC(5));
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "--wav")) {
        src_fn s = src_tune;
        if (argc >= 4) {
            if (!wav_read(argv[3])) {
                fprintf(stderr, "%s : il faut un WAV 16 bits à 48 kHz d'au moins une seconde\n", argv[3]);
                return 2;
            }
            s = src_wav;
        }
        extraits(argv[2], s);
        return 0;
    }
    t_neutre();
    t_vitesse();
    t_transitions();
    t_envers();
    t_boucle();
    t_scratch();
    t_direct();
    t_pause();
    t_ambient();
    t_sauts();
    t_coupure();
    t_hasard(48000);
    t_hasard(32000);
    printf("%d vérifications, %d échec%s\n", checks, fails, fails > 1 ? "s" : "");
    return fails != 0;
}
