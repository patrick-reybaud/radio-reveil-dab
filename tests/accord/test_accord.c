/* L'accord du récepteur DAB face à un récepteur simulé.
 *
 * On ne sait pas comment le vrai récepteur accroche un multiplex : il n'est pas documenté. On en simule
 * donc plusieurs, et on vérifie que la nouvelle façon de l'accorder s'en sort avec tous, y compris ceux
 * avec lesquels l'ancienne (dix ordres, puis deux secondes sans le regarder) n'y arrivait jamais. Les
 * durées des ordres sont celles relevées dans les journaux du poste : 0,19 s quand rien n'est détecté. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "accord.h"
#include "c100.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

static uint32_t now;
uint32_t platform_millis(void) { return now; }

/* ---------------------------------------------------------------- récepteur simulé */

static struct {
    uint32_t need_ms;       /* temps de recherche sans interruption pour se caler */
    bool alone;             /* continue de chercher après un ordre manqué */
    bool listen_only;       /* ne cherche que si une écoute est lancée */
    int percent;            /* ou : chance qu'un ordre verrouille */
    bool mute;              /* ne répond plus */
    /* état */
    bool searching, locked, streaming;
    uint32_t since;
    uint32_t fic, msc, last;
    unsigned orders;
} rx;

static void rx_run(void)
{
    if (rx.searching && !rx.locked && now - rx.since >= rx.need_ms)
        rx.locked = true, rx.last = now;
    if (rx.locked)
        while (now - rx.last >= 96) {
            rx.last += 96;
            if (rx.fic < 4 * C100_FIC_LEN)
                rx.fic += C100_FIC_LEN;
            if (rx.streaming && rx.msc < 8000)
                rx.msc += 4 * 264;
        }
}

static void pass(uint32_t ms)
{
    now += ms;
    rx_run();
}

static bool tune_once(uint8_t reply[4])
{
    rx.orders++;
    rx.locked = false;          /* un ordre fait repartir de zéro */
    rx.streaming = false;
    rx.searching = !rx.listen_only;
    rx.since = now;
    pass(168);
    if (rx.percent && rand() % 100 < rx.percent)
        rx.locked = true, rx.last = now;
    if (!rx.locked && !rx.alone)
        rx.searching = false;
    reply[0] = rx.locked;
    return rx.locked;
}

static uint8_t last_reply[4];
bool c100_tune(uint32_t khz, int attempts)
{
    (void)khz;
    for (int i = 0; i < attempts && !rx.mute; i++) {
        if (tune_once(last_reply))
            return true;
        pass(20);
    }
    return false;
}
void c100_tune_reply(uint8_t out[4]) { memcpy(out, last_reply, 4); }
bool c100_status(c100_status_t *st)
{
    pass(2);
    if (rx.mute)
        return false;
    st->fic = (uint16_t)rx.fic;
    st->msc = (uint16_t)rx.msc;
    st->pkt = 0;
    st->signal = rx.locked ? 130 : 8000;
    return true;
}
bool c100_read_fic(uint8_t fic[C100_FIC_LEN])
{
    pass(2);
    if (rx.fic < C100_FIC_LEN)
        return false;
    memset(fic, 0, C100_FIC_LEN);
    rx.fic -= C100_FIC_LEN;
    return true;
}
bool c100_start_audio(uint32_t khz, uint16_t bitrate, uint8_t subch)
{
    (void)khz, (void)bitrate, (void)subch;
    pass(5);
    if (rx.mute)
        return false;
    rx.streaming = true;
    if (!rx.locked && (rx.listen_only || rx.alone))
        rx.searching = true, rx.since = now;
    return true;
}

static uint32_t cancel_at;
static bool idle(uint32_t ms)
{
    pass(ms);
    return cancel_at && now >= cancel_at;
}

static void receiver(uint32_t need_ms, bool alone, bool listen_only, int percent)
{
    memset(&rx, 0, sizeof rx);
    rx.need_ms = need_ms, rx.alone = alone, rx.listen_only = listen_only, rx.percent = percent;
    cancel_at = 0;
}

/* ---------------------------------------------------------------- les deux façons */

/* Radio 0.16.2 et avant. Retourne le temps mis, en ms, ou 0 si rien au bout de `limit`. */
static uint32_t before(uint32_t limit)
{
    uint32_t t0 = now;
    while (now - t0 < limit) {
        if (c100_tune(197648, 10) && c100_start_audio(197648, 88, 10))
            return now - t0;
        idle(2000);
    }
    return 0;
}

static accord_info_t info;
static unsigned tries;
static uint32_t after(uint32_t limit)
{
    uint32_t t0 = now;
    for (tries = 1; now - t0 < limit; tries++) {
        if (accord_try(197648, 88, 10, accord_how(tries), idle, &info) == ACCORD_LOCKED)
            return now - t0;
        idle(50);
    }
    return 0;
}

int main(void)
{
    uint32_t a, b;
    printf("accord du récepteur : avant (0.16.2) et maintenant\n");

    receiver(100, false, false, 0);
    a = before(60000);
    receiver(100, false, false, 0);
    b = after(60000);
    printf("   bonne réception                          %5.1f s  %5.1f s (essai %u)\n", a / 1000., b / 1000., tries);
    CHECK(a && b && b <= a + 50 && tries == 1 && info.how == ACCORD_ORDERS && !info.waited && rx.streaming);

    for (uint32_t need = 500; need <= 4000; need += 500) {
        receiver(need, true, false, 0);
        a = before(120000);
        receiver(need, true, false, 0);
        b = after(120000);
        printf("   se cale en %.1f s si on le laisse chercher  ", need / 1000.);
        a ? printf("%5.1f s", a / 1000.) : printf("jamais ");
        printf("  %5.1f s (essai %u, %s)\n", b / 1000., tries, accord_name(info.how));
        CHECK(!a && b && b < 9000 && info.waited && rx.streaming && rx.locked);
    }

    receiver(3000, false, true, 0);
    a = before(120000);
    receiver(3000, false, true, 0);
    b = after(120000);
    printf("   ne cherche que pendant une écoute        ");
    a ? printf("%5.1f s", a / 1000.) : printf("jamais ");
    printf("  %5.1f s (essai %u, %s)\n", b / 1000., tries, accord_name(info.how));
    CHECK(!a && b && b < 20000 && info.how == ACCORD_LISTEN && info.waited);

    /* un récepteur qui n'accroche qu'au hasard d'un ordre : moins d'ordres par minute, donc plus lent
     * qu'avant, mais pas plus de trois fois */
    double sa = 0, sb = 0;
    for (int i = 0; i < 400; i++) {
        receiver(1u << 30, false, false, 3);
        a = before(3600000);
        receiver(1u << 30, false, false, 3);
        b = after(3600000);
        CHECK(a && b);
        sa += a, sb += b;
    }
    printf("   accroche au hasard d'un ordre (3 sur 100)%5.1f s  %5.1f s en moyenne\n", sa / 400e3, sb / 400e3);
    CHECK(sb < 3 * sa);

    /* ce qui restait dans les tampons d'un accord précédent ne passe pas pour un verrouillage */
    receiver(1u << 30, true, false, 0);
    rx.fic = 3 * C100_FIC_LEN;
    rx.msc = 5000;
    CHECK(accord_wait(3000, 0, idle, &info) == ACCORD_NOTHING);
    rx.fic = 3 * C100_FIC_LEN;
    CHECK(accord_wait(3000, 264, idle, &info) == ACCORD_NOTHING);
    CHECK(accord_try(197648, 88, 10, ACCORD_LISTEN, idle, &info) == ACCORD_NOTHING);

    /* une commande qui arrive interrompt l'attente aussitôt */
    receiver(1u << 30, true, false, 0);
    cancel_at = now + 1200;
    uint32_t t0 = now;
    CHECK(accord_try(197648, 88, 10, ACCORD_ALONE, idle, &info) == ACCORD_CANCELLED && now - t0 < 1400);
    cancel_at = 0;

    /* récepteur qui ne répond plus : dit, sans attendre la fin */
    receiver(1u << 30, true, false, 0);
    rx.mute = true;
    t0 = now;
    CHECK(accord_try(197648, 88, 10, ACCORD_ALONE, idle, &info) == ACCORD_MUTE && now - t0 < 1000);
    CHECK(accord_try(197648, 88, 10, ACCORD_LISTEN, idle, &info) == ACCORD_NOTHING);

    /* l'ordre des façons : les ordres répétés d'abord et une fois sur deux, les trois en quatre essais */
    CHECK(accord_how(1) == ACCORD_ORDERS && accord_how(2) == ACCORD_ALONE && accord_how(3) == ACCORD_ORDERS &&
          accord_how(4) == ACCORD_LISTEN && accord_how(5) == ACCORD_ORDERS);

    printf("accord : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
