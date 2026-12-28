/* Tampon du son du téléphone : le vrai btaudio.c, un téléphone et une sortie audio simulés, milliseconde
 * par milliseconde.
 *
 * Le téléphone envoie 44 100 trames par seconde, par paquets de 5 ms comme la liaison les apporte. Un « trou »
 * est une durée pendant laquelle rien n'arrive (Bluetooth occupé ailleurs), suivie de tout le son retenu,
 * d'un coup : c'est ce que fait un téléphone. La sortie audio joue 48 trames par milliseconde. */
#include <stdio.h>
#include <string.h>

#define section(nom) unused   /* la SDRAM de la carte : sans objet ici */
#include "../../firmware/App/bt/btaudio.c"

TickType_t test_ticks;
void (*test_tap)(const int16_t *, uint32_t);

/* ---------------------------------------------------------------- sortie audio */
static uint32_t out_level, out_silence_ms, regulated_to;
uint32_t audio_out_level(void) { return out_level; }
uint32_t audio_out_free(void) { return 96000u - out_level; }
uint32_t audio_out_write(const int16_t *f, uint32_t n) { (void)f; out_level += n; return n; }
void audio_out_regulate(uint32_t level, uint32_t target) { (void)level; if (target) regulated_to = target; }

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

/* ---------------------------------------------------------------- téléphone */
static uint32_t owed_x10;       /* trames dues par le téléphone, en dixièmes */
static uint32_t hole_until;     /* rien n'arrive avant cet instant */

/* Une milliseconde : le téléphone, la tâche audio (toutes les 5 ms), le haut-parleur */
static void tick(bool playing)
{
    static int16_t pcm[240 * 2];
    test_ticks++;
    if (playing)
        owed_x10 += 441;
    if (test_ticks >= hole_until && test_ticks % 5 == 0) {
        /* la liaison apporte 240 trames par paquet, et plusieurs paquets par tour après un trou */
        for (int k = 0; k < 4 && owed_x10 >= 10; k++) {
            uint32_t n = owed_x10 / 10 > 240 ? 240 : owed_x10 / 10;
            btaudio_feed(pcm, n, 44100);
            owed_x10 -= n * 10;
        }
    }
    static bool was;
    bool act = btaudio_active();
    if (act && test_ticks % 5 == 0)
        btaudio_pump();
    if (act && was) {
        if (out_level >= 48)
            out_level -= 48;
        else
            out_silence_ms++;   /* le haut-parleur n'a rien à jouer */
    } else if (!act) {
        out_level = 0;
    }
    was = act;
}

static void run(uint32_t ms, bool playing)
{
    for (uint32_t i = 0; i < ms; i++)
        tick(playing);
}

static uint32_t delay_ms(void)
{
    btaudio_stats_t s;
    btaudio_stats(&s);
    return (s.level + out_level) / 48u;
}

int main(void)
{
    btaudio_stats_t s;
    btaudio_init();

    printf("1. flux régulier, une minute\n");
    run(60000, true);
    btaudio_stats(&s);
    printf("   retard %u ms, visé %u ms, coupures %u\n", (unsigned)delay_ms(), (unsigned)s.target_ms, (unsigned)s.underruns);
    CHECK(s.active && s.underruns == 0 && s.target_ms == 250 && s.dropped == 0 && s.trimmed == 0);
    CHECK(delay_ms() >= 190 && delay_ms() <= 260 && out_silence_ms == 0 && regulated_to == 12000);

    printf("2. un trou de 400 ms toutes les dix secondes, pendant deux minutes\n");
    uint32_t cuts0 = s.underruns;
    for (int i = 0; i < 12; i++) {
        hole_until = test_ticks + 400;
        run(10000, true);
        btaudio_stats(&s);
        printf("   trou %2d : coupures %u, avance visée %u ms, retard %u ms\n", i + 1, (unsigned)(s.underruns - cuts0),
               (unsigned)s.target_ms, (unsigned)delay_ms());
    }
    /* l'avance s'est allongée après les premières coupures, et les trous suivants passent sans s'entendre
     * (avant : une coupure à chaque trou, douze en tout) */
    CHECK(s.underruns - cuts0 >= 1 && s.underruns - cuts0 <= 3);
    CHECK(s.target_ms >= 350 && s.target_ms <= 550 && s.dropped == 0);
    CHECK(delay_ms() <= s.target_ms + 260);

    printf("3. plus de trous : l'avance revient, 50 ms toutes les cinq minutes\n");
    uint32_t was_target = s.target_ms, cuts1 = s.underruns;
    run(301000, true);
    btaudio_stats(&s);
    CHECK(s.target_ms == was_target - 50 && s.underruns == cuts1);
    run(3600000, true);
    btaudio_stats(&s);
    printf("   une heure plus tard : avance visée %u ms, coupures de plus %u\n", (unsigned)s.target_ms, (unsigned)(s.underruns - cuts1));
    CHECK(s.target_ms == 250 && s.underruns == cuts1);

    printf("4. rafale sans coupure : le retard ne reste pas allongé\n");
    /* 200 ms de trou : pas de coupure (250 ms d'avance), mais rien de plus non plus. Puis une vraie rafale :
     * 600 ms de son en trop d'un coup (le téléphone rattrape un retard qu'il avait pris) */
    hole_until = test_ticks + 200;
    run(5000, true);
    btaudio_stats(&s);
    CHECK(s.underruns == cuts1 && s.trimmed == 0);
    owed_x10 += 6000 * 441 / 10;
    run(1000, true);
    uint32_t swollen = delay_ms();
    run(4000, true);
    btaudio_stats(&s);
    printf("   retard %u ms après la rafale, %u ms quatre secondes plus tard (%u ms sautés)\n", (unsigned)swollen,
           (unsigned)delay_ms(), (unsigned)(s.trimmed / 48u));
    CHECK(swollen > 700 && delay_ms() <= 300 && s.trimmed > 0 && s.dropped == 0 && s.underruns == cuts1);

    printf("5. pause sur le téléphone, puis reprise : ni coupure comptée, ni avance changée\n");
    run(3000, false);
    CHECK(!btaudio_active());
    run(5000, true);
    btaudio_stats(&s);
    CHECK(s.active && s.underruns == cuts1 && s.target_ms == 250);

    printf("6. coupure sans rafale : l'avance allongée vaut dès cette coupure\n");
    /* Un trou de 400 ms, et le téléphone ne renvoie pas ce qu'il a retenu : le son revient à sa cadence. Le
     * poste ne recommence à jouer qu'avec la nouvelle avance (350 ms visés, 300 au départ), pas avec
     * l'ancienne : sinon l'horloge du codec mettrait un quart d'heure à la refaire. */
    hole_until = test_ticks + 400;
    run(400, true);
    owed_x10 = 0;
    run(3000, true);
    btaudio_stats(&s);
    printf("   coupures de plus %u, avance visée %u ms, retard %u ms\n", (unsigned)(s.underruns - cuts1), (unsigned)s.target_ms, (unsigned)delay_ms());
    CHECK(s.underruns == cuts1 + 1 && s.target_ms == 350 && delay_ms() >= 290 && delay_ms() <= 360);
    /* et l'avance ne dépasse jamais trois quarts de seconde */
    for (int i = 0; i < 12; i++) {
        hole_until = test_ticks + 900;
        run(900, true);
        owed_x10 = 0;
        run(4000, true);
    }
    btaudio_stats(&s);
    CHECK(s.target_ms == 750 && delay_ms() <= 760);

    printf(fails ? "%d échec(s)\n" : "tout est bon\n", fails);
    return fails != 0;
}
