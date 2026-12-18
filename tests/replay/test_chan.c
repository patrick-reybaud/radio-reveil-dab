/* Essai sur le poste des canaux de données ESP32 → radio : les deux vraies moitiés du protocole
 * (esp32/main/chan.c et firmware/App/replay/rpchan.c) reliées par une liaison qui perd des paquets
 * dans chaque sens. On vérifie que les deux flux arrivent entiers, dans l'ordre, sans mélange, y
 * compris quand on change de flux en cours de route.
 *
 *   make -C tests/replay
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chan.h"
#include "rpchan.h"

static uint32_t rnd_state = 1;
static uint32_t rnd(uint32_t n)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (rnd_state >> 8) % n;
}

/* Octet attendu à la position `o` du flux `s` */
static uint8_t pattern(uint32_t s, uint32_t o)
{
    uint32_t x = (o + 1) * 2654435761u ^ s * 40503u;
    return (uint8_t)(x >> 24);
}

static uint32_t got[BL_CH_COUNT], bad, hold[BL_CH_COUNT], serial[BL_CH_COUNT];
static bool ended[BL_CH_COUNT];
#define RING 16384u

static bool want(int ch) { (void)ch; return rnd(20) != 0; }
static uint32_t room(int ch) { return RING - hold[ch]; }
static void on_data(int ch, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        bad += p[i] != pattern(serial[ch], got[ch] + i);
    got[ch] += n;
    hold[ch] += n;
    if (hold[ch] > RING)
        bad++;
}
static void on_end(int ch) { ended[ch] = true; }

static uint8_t buf0[65536], buf1[8192];

static int run(uint32_t loss, uint32_t size0, uint32_t size1, uint32_t seed, bool restart)
{
    static const rpchan_ops_t ops = {want, room, on_data, on_end};
    static uint32_t count;
    rnd_state = seed;
    uint32_t size[2] = {size0, size1}, wr[2] = {0, 0};
    uint8_t gen[2];
    chan_init(BL_CH_AUDIO, buf0, sizeof buf0);
    chan_init(BL_CH_LIST, buf1, sizeof buf1);
    rpchan_init(&ops);
    bad = 0;
    for (int c = 0; c < 2; c++) {
        gen[c] = rpchan_open(c);
        chan_open(c, gen[c]);
        got[c] = hold[c] = 0;
        ended[c] = false;
        serial[c] = ++count;
    }
    uint8_t radio_tx[4] = {0}, modem_tx[BL_PCM_BYTES];
    bool radio_has = false, modem_has = false;
    uint32_t grant = 0, steps = 0, restart_at = restart ? size0 / 3 : 0xFFFFFFFFu;
    (void)radio_tx;
    while ((!ended[0] || !ended[1]) && steps < 2000000) {
        steps++;
        /* les écrivains du modem, par morceaux irréguliers */
        for (int c = 0; c < 2; c++) {
            uint8_t tmp[3000];
            uint32_t n = rnd(sizeof tmp);
            if (n > size[c] - wr[c])
                n = size[c] - wr[c];
            for (uint32_t i = 0; i < n; i++)
                tmp[i] = pattern(serial[c], wr[c] + i);
            int w = chan_write(c, gen[c], tmp, n);
            if (w > 0)
                wr[c] += (uint32_t)w;
            if (wr[c] == size[c])
                chan_finish(c, gen[c]);
            /* la radio consomme */
            uint32_t d = rnd(1500);
            hold[c] -= d < hold[c] ? d : hold[c];
        }
        if (got[0] > restart_at) {
            /* déplacement dans l'émission : nouveau flux pendant que l'ancien est en route */
            restart_at = 0xFFFFFFFFu;
            gen[0] = rpchan_open(0);
            serial[0] = ++count;
            got[0] = hold[0] = wr[0] = 0;
            chan_open(0, gen[0]);
        }
        /* Chaque côté prépare son paquet avant l'échange */
        radio_has = rpchan_grant(&grant);
        /* (celui du modem a été préparé à la fin de l'échange précédent) */
        bool miso_ok = rnd(1000) >= loss, mosi_ok = rnd(1000) >= loss, empty = rnd(1000) < loss / 4;
        if (empty) {
            chan_undo();      /* échange vide : rien n'est parti, le modem réarme */
            modem_has = chan_fill(modem_tx);
            continue;
        }
        uint8_t in_flight[BL_PCM_BYTES];
        bool in_has = modem_has;
        memcpy(in_flight, modem_tx, sizeof in_flight);
        if (radio_has && mosi_ok)
            chan_grant(grant);
        modem_has = chan_fill(modem_tx);
        if (in_has && miso_ok)
            rpchan_receive(in_flight);
    }
    int fail = bad || got[0] != size0 || got[1] != size1 || !ended[0] || !ended[1];
    printf("%s pertes %4.1f %%, %7lu + %6lu octets%s : %lu échanges, %.0f %% du débit maximal\n", fail ? "ÉCHEC" : "ok   ",
           loss / 10.0, (unsigned long)size0, (unsigned long)size1, restart ? ", flux changé en route" : "",
           (unsigned long)steps, 100.0 * (size0 + size1) / BL_DATA_MAX / steps);
    return fail;
}

int main(void)
{
    int fails = 0;
    fails += run(0, 3000000, 20000, 1, false);
    fails += run(1, 3000000, 20000, 2, false);
    fails += run(50, 1000000, 20000, 3, false);
    fails += run(300, 300000, 5000, 4, false);
    fails += run(20, 1000000, 20000, 5, true);
    fails += run(0, 0, 1, 6, false);           /* flux vides ou minuscules */
    fails += run(100, 20000000, 100, 7, false); /* au-delà des 24 bits de position */
    for (uint32_t s = 10; s < 210; s++) {
        rnd_state = s;
        uint32_t a = rnd(60000), b = rnd(9000), l = rnd(200);
        if (run(l, a, b, s, s & 1))
            fails++;
    }
    printf(fails ? "%d échecs\n" : "tout passe\n", fails);
    return fails != 0;
}
