/* L'accord du récepteur DAB face à un récepteur simulé.
 *
 * Le vrai récepteur n'est pas documenté. Le modèle principal est celui du journal du 26/12/2026 (radio
 * 0.17.0) : il est calé, son tuner lit un bon signal, mais l'ordre d'accord répond « non verrouillé », et
 * rien n'arrive (ni FIC ni son) tant qu'une écoute n'est pas lancée ; le son vient alors en 1,9 s. Les
 * autres modèles sont des suppositions : la façon d'accorder doit s'en sortir avec tous. « Avant » est la
 * boucle de la radio 0.17.0, recopiée ici. */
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

#define ALWAYS 100
static struct {
    /* modèle */
    uint32_t on_air;        /* la fréquence où il y a un multiplex */
    int order_percent;      /* chance qu'un ordre réponde « verrouillé » quand il y a un multiplex */
    uint32_t order_ms;      /* durée d'un ordre quand il y a un multiplex (0,19 s sinon) */
    uint32_t listen_ms;     /* une écoute se cale en ce temps ; 0 = jamais */
    bool needs_order;       /* l'écoute ne change pas de fréquence d'elle-même */
    bool mute;
    /* état */
    uint32_t khz, listen_khz;
    bool said_locked, streaming, synced;
    uint32_t since, fic, msc, last;
    uint8_t subch, msc_of;  /* sous-canal écouté ; celui des octets en attente */
    unsigned orders, mixed;
} rx;

static uint32_t at(void) { return rx.streaming && !rx.needs_order ? rx.listen_khz : rx.khz; }

static void rx_run(void)
{
    bool here = at() == rx.on_air;
    if (rx.streaming && !rx.synced && here && (rx.said_locked || (rx.listen_ms && now - rx.since >= rx.listen_ms)))
        rx.synced = true, rx.last = now;
    if (!(rx.synced || (rx.said_locked && here)))
        return;
    while (now - rx.last >= 96) {
        rx.last += 96;
        if (rx.fic < 4 * C100_FIC_LEN)
            rx.fic += C100_FIC_LEN;
        if (rx.streaming && rx.msc < 8000) {
            if (rx.msc && rx.msc_of != rx.subch)
                rx.mixed++;
            rx.msc += 4 * 264, rx.msc_of = rx.subch;
        }
    }
}

static void pass(uint32_t ms)
{
    while (ms--) {
        now++;
        rx_run();
    }
}

static uint8_t last_reply[4];
static uint32_t khz_known;
uint32_t c100_khz(void) { return khz_known; }
bool c100_tune(uint32_t khz, int attempts)
{
    rx.streaming = false;
    for (int i = 0; i < attempts && !rx.mute; i++) {
        rx.orders++;
        rx.said_locked = rx.synced = false;
        rx.khz = khz_known = khz;
        pass(khz == rx.on_air ? rx.order_ms : 168);
        rx.said_locked = khz == rx.on_air && rand() % 100 < rx.order_percent;
        rx.last = now;
        memset(last_reply, 0, sizeof last_reply);
        last_reply[0] = rx.said_locked;
        if (rx.said_locked)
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
    st->signal = at() == rx.on_air ? 70 : 8000;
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
int c100_read_msc(uint8_t *out, uint16_t n)
{
    pass(2);
    if (rx.mute)
        return -1;
    n = n < rx.msc ? n : (uint16_t)rx.msc;
    memset(out, 0, n);
    rx.msc -= n;
    return n;
}
bool c100_start_audio(uint32_t khz, uint16_t bitrate, uint8_t subch)
{
    (void)bitrate;
    rx.streaming = false;
    pass(5);
    if (rx.mute)
        return false;
    rx.streaming = true;
    rx.synced = false;
    rx.listen_khz = khz;
    rx.subch = subch;
    rx.since = now;
    return true;
}

static uint32_t cancel_at;
static bool idle(uint32_t ms)
{
    pass(ms);
    return cancel_at && now >= cancel_at;
}

#define B8 197648u
#define A8 195936u
static void receiver(int order_percent, uint32_t order_ms, uint32_t listen_ms)
{
    memset(&rx, 0, sizeof rx);
    rx.on_air = B8, rx.order_percent = order_percent, rx.order_ms = order_ms, rx.listen_ms = listen_ms;
    khz_known = 0;
    cancel_at = 0;
}

/* ---------------------------------------------------------------- les deux façons */

/* Radio 0.17.0. Retourne le temps mis pour que le son arrive, en ms, ou 0 si rien au bout de `limit`. */
static uint32_t before(uint32_t limit)
{
    uint32_t t0 = now;
    c100_status_t cs;
    uint8_t fic[C100_FIC_LEN];
    for (unsigned n = 0; now - t0 < limit; n++) {
        bool ok = false;
        uint32_t w0;
        if (n % 4 == 3)
            c100_start_audio(B8, 88, 10);
        else if (c100_tune(B8, n % 4 == 1 ? 1 : 10))
            ok = true;
        unsigned blocks = 0;
        for (w0 = now; !ok && now - w0 < (n % 4 == 0 || n % 4 == 2 ? 1000u : 5000u); idle(50)) {
            c100_status(&cs);
            if (n % 4 == 3 && cs.msc >= 528)
                ok = true;
            while (cs.fic >= C100_FIC_LEN && c100_read_fic(fic)) {
                cs.fic = (uint16_t)(cs.fic - C100_FIC_LEN);
                if (++blocks >= 2)
                    ok = true;
            }
        }
        if (ok) {
            if (n % 4 != 3)
                c100_start_audio(B8, 88, 10);
            for (w0 = now; now - w0 < 4000 && rx.msc < 528;)
                idle(8);
            return now - t0;
        }
        idle(50);
    }
    return 0;
}

static accord_info_t info;
static unsigned tries;
static uint32_t after_sub(uint8_t subch, uint32_t limit)
{
    uint32_t t0 = now;
    for (tries = 1; now - t0 < limit; tries++) {
        if (accord_try(B8, 88, subch, accord_how(tries, c100_khz() == B8), idle, &info) == ACCORD_LOCKED)
            return now - t0;
        idle(50);
    }
    return 0;
}
static uint32_t after(uint32_t limit) { return after_sub(10, limit); }

static void show(const char *what, uint32_t a, uint32_t b)
{
    printf("   %s", what);
    a ? printf("%6.1f s", a / 1000.) : printf("  jamais");
    b ? printf("  %6.1f s (essai %u, %s)\n", b / 1000., tries, accord_name(info.how)) : printf("   jamais\n");
}

int main(void)
{
    uint32_t a, b, t0;
    printf("accord du récepteur :                          0.17.0  maintenant\n");

    /* le cas du poste : calé, mais l'ordre répond non */
    receiver(0, 1000, 1850);
    a = before(120000);
    receiver(0, 1000, 1850);
    b = after(120000);
    show("mise en marche, l'ordre répond toujours non  ", a, b);
    CHECK(a > 25000 && b && b < 3500 && tries == 1 && info.how == ACCORD_ORDER && info.waited && rx.streaming);

    /* autre station du même multiplex, cinq secondes après : pas d'ordre du tout, et rien de l'ancienne */
    rx.msc = 5000;
    unsigned given = rx.orders;
    b = after_sub(8, 120000);
    show("puis autre station du même multiplex         ", 0, b);
    CHECK(b && b < 2500 && tries == 1 && info.how == ACCORD_LISTEN && rx.orders == given && rx.subch == 8);
    CHECK(rx.msc < 5000 && rx.msc_of == 8 && rx.mixed == 0);

    /* bonne réception, ordres qui répondent juste : pas plus long qu'avant */
    receiver(ALWAYS, 1000, 1850);
    a = before(60000);
    receiver(ALWAYS, 1000, 1850);
    b = after(60000);
    show("l'ordre répond oui du premier coup           ", a, b);
    CHECK(a && b && b <= a + 100 && tries == 1 && !info.waited);

    /* l'écoute ne se cale jamais d'elle-même : seuls les ordres comptent */
    double sa = 0, sb = 0;
    for (int i = 0; i < 400; i++) {
        receiver(20, 1000, 0);
        a = before(3600000);
        receiver(20, 1000, 0);
        b = after(3600000);
        CHECK(a && b);
        sa += a, sb += b;
    }
    printf("   l'écoute ne cale jamais, l'ordre 1 fois sur 5 %4.1f s  %6.1f s en moyenne\n", sa / 400e3, sb / 400e3);
    CHECK(sb < 5 * sa);

    /* l'écoute se cale, plus ou moins vite */
    for (uint32_t ms = 500; ms <= 3500; ms += 1000) {
        receiver(0, 190, ms);
        b = after(120000);
        CHECK(b && b < 4500 && tries == 1);
    }

    /* l'écoute ne change pas de fréquence d'elle-même : on vient d'un autre multiplex, il faut un ordre */
    receiver(0, 1000, 1850);
    rx.needs_order = true;
    rx.khz = khz_known = A8;
    b = after(120000);
    CHECK(b && tries == 1 && info.how == ACCORD_ORDER && rx.khz == B8);

    /* rien sur cette fréquence : jamais calé, même avec du son et du FIC restés d'avant */
    receiver(ALWAYS, 1000, 1850);
    rx.on_air = A8;
    rx.fic = 3 * C100_FIC_LEN, rx.msc = 5000;
    CHECK(after(60000) == 0 && info.signal == 8000);
    CHECK(accord_try(B8, 88, 10, ACCORD_ORDERS, idle, &info) == ACCORD_NOTHING && info.orders == 10 && !info.detected);
    rx.fic = 3 * C100_FIC_LEN;
    t0 = now;
    CHECK(accord_fic(B8, 88, 10, 5, false, idle, &info) == ACCORD_NOTHING && now - t0 < 1200);   /* canal vide : vite passé */
    rx.fic = 3 * C100_FIC_LEN;
    CHECK(accord_fic(B8, 88, 10, 5, true, idle, &info) == ACCORD_NOTHING && now - t0 > 4000);

    /* trois ordres au plus quand le tuner lit un signal */
    receiver(0, 190, 1850);
    CHECK(accord_try(B8, 88, 10, ACCORD_ORDERS, idle, &info) == ACCORD_LOCKED && info.orders == 3 && info.detected);

    /* recherche : un canal inconnu où l'ordre répond non n'est plus perdu, si l'écoute amène le FIC */
    receiver(0, 1000, 1850);
    CHECK(accord_fic(B8, 88, 1, 5, false, idle, &info) == ACCORD_LOCKED && info.waited && info.detected);
    receiver(ALWAYS, 1000, 1850);
    CHECK(accord_fic(B8, 88, 1, 5, false, idle, &info) == ACCORD_LOCKED && !info.waited && !rx.streaming);

    /* une commande qui arrive interrompt l'essai, y compris entre deux ordres */
    receiver(0, 1000, 0);
    cancel_at = now + 2200, t0 = now;
    CHECK(accord_try(B8, 88, 10, ACCORD_ORDER, idle, &info) == ACCORD_CANCELLED && now - t0 < 2400);
    receiver(0, 1000, 0);
    rx.on_air = 0;
    cancel_at = now + 600, t0 = now;
    CHECK(accord_try(B8, 88, 10, ACCORD_ORDERS, idle, &info) == ACCORD_CANCELLED && now - t0 < 900);

    /* récepteur qui ne répond plus : dit, sans attendre la fin */
    for (int how = ACCORD_LISTEN; how <= ACCORD_ORDERS; how++) {
        receiver(0, 1000, 0);
        rx.mute = true, t0 = now;
        CHECK(accord_try(B8, 88, 10, (accord_how_t)how, idle, &info) == ACCORD_MUTE && now - t0 < 1000);
    }

    /* l'ordre des façons : sans ordre quand il est déjà là ; ensuite les trois, l'une après l'autre */
    CHECK(accord_how(1, true) == ACCORD_LISTEN && accord_how(1, false) == ACCORD_ORDER);
    CHECK(accord_how(2, true) == ACCORD_ORDER && accord_how(3, true) == ACCORD_ORDERS && accord_how(4, true) == ACCORD_LISTEN &&
          accord_how(5, true) == ACCORD_ORDER);

    printf("accord : %d contrôles, %d échec(s)\n", checks, fails);
    return fails != 0;
}
