/* Essai sur le poste du replay complet côté radio : lecteur et catalogue (firmware/App/replay),
 * reliés au vrai canal de données du modem (esp32/main/chan.c). Le « modem » d'essai lit un MP3
 * dans un fichier, à un débit et avec des pannes choisis ; la « sortie audio » consomme 48 000
 * trames par seconde de temps simulé.
 *
 *   test_player <fichier.mp3>     sans en-tête ID3, 128 kbit/s
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "chan.h"
#include "clock.h"
#include "platform.h"
#include "replay.h"
#include "rpplayer.h"

TickType_t test_ticks = 1000;
static int fails;
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

/* ------------------------------------------------ sortie audio */
static uint32_t level, written, silence_ms;
static double energy;
static int16_t last_l;
static uint32_t jumps;
uint32_t audio_out_write(const int16_t *f, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        energy += (double)f[2 * i] * f[2 * i];
        jumps += abs(f[2 * i] - last_l) > 30000;
        last_l = f[2 * i];
    }
    level += n;
    written += n;
    return n;
}
uint32_t audio_out_level(void) { return level; }
uint32_t audio_out_free(void) { return 48000 - level; }
void audio_out_flush(void) { level = 0; }

/* ------------------------------------------------ temps */
static int64_t utc0 = 1797442200;   /* mercredi 16 décembre 2026, 18 h 30 à Paris */
int64_t clock_utc(void) { return utc0 + test_ticks / 1000; }
void clock_set_utc(int64_t u, uint16_t ms, bool d) { (void)u, (void)ms, (void)d; }
uint32_t platform_millis(void) { return test_ticks; }

/* ------------------------------------------------ modem d'essai */
static uint8_t *mp3;
static uint32_t mp3_len;
static uint8_t ring0[65536], ring1[16384];
static struct {
    uint32_t pos;
    uint8_t gen;
    bool on;
} st;
static struct {
    char text[8192];
    uint32_t len, done, due;
    uint8_t gen;
} li;
static char sent[64][48];
static int n_sent;
static uint32_t net_bytes_ms = 60;       /* débit du Wi-Fi, octets par ms */
static bool net_down_, modem_absent;
static char event[48];
static const char *api_fail;
static uint32_t next_id = 5000, api_ms = 3000;

bool btlink_send(const char *t)
{
    if (modem_absent)
        return false;
    snprintf(sent[n_sent++ % 64], 48, "%s", t);
    CHECK(strlen(t) < BL_MSG_MAX);
    unsigned gen, h;
    unsigned long id, sec, a;
    char s[32], c[24];
    if (sscanf(t, "RP PLAY %lu %lu %u", &id, &sec, &gen) == 3) {
        st.gen = (uint8_t)gen;
        st.pos = (uint32_t)sec * 16000;
        st.on = true;
        chan_open(BL_CH_AUDIO, st.gen);
        snprintf(event, sizeof event, id == 666 ? "RP ERR %u GONE" : "RP INFO %u %lu 16000", gen, (unsigned long)mp3_len);
        if (id == 666)
            st.on = false;
    } else if (!strcmp(t, "RP STOP") || !strcmp(t, "RP OFF")) {
        st.on = false;
        chan_close(BL_CH_AUDIO);
    } else if (sscanf(t, "RP DAY %31s %lu %u %u", s, &a, &h, &gen) == 4) {
        /* une diffusion par demi-heure, la moitié sans fichier */
        li.len = 0;
        if (api_fail)
            li.len = (uint32_t)sprintf(li.text, "E\t%s\n", api_fail);
        else {
            for (unsigned i = 0; i < h * 2; i++)
                li.len += (uint32_t)sprintf(li.text + li.len, "I\t%u\t%lu\t%u\t1\tÉmission %u\tTitre de %lu\n", next_id++,
                                            a + i * 1800, 1700, i % 3, a + i * 1800);
            li.len += (uint32_t)sprintf(li.text + li.len, "N\t%u\t\n", h);
        }
        li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
        chan_open(BL_CH_LIST, li.gen);
    } else if (sscanf(t, "RP SHOW %lu %23s %u", &id, c, &gen) == 3) {
        li.len = 0;
        int page = !strcmp(c, "-") ? 0 : 1;
        for (int i = 0; i < 20; i++)
            li.len += (uint32_t)sprintf(li.text + li.len, "I\t%u\t%lu\t%u\t1\t\tÉpisode %d\n", next_id++,
                                        (unsigned long)(utc0 - 86400 * (page * 20 + i)), 3000, page * 20 + i);
        li.len += (uint32_t)sprintf(li.text + li.len, "N\t2\t%s\n", page ? "" : "MjA=");
        li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
        chan_open(BL_CH_LIST, li.gen);
    }
    return true;
}

static uint32_t rnd_state = 7, loss;
static bool lost(void)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (rnd_state >> 8) % 1000 < loss;
}

/* Une milliseconde de vie des deux cartes */
static void tick(void)
{
    static uint8_t modem_pkt[BL_PCM_BYTES];
    static bool modem_has;
    static double out_acc;
    test_ticks++;
    if (st.on && !net_down_) {
        uint32_t n = net_bytes_ms < mp3_len - st.pos ? net_bytes_ms : mp3_len - st.pos;
        int w = chan_write(BL_CH_AUDIO, st.gen, mp3 + st.pos, n);
        if (w > 0)
            st.pos += (uint32_t)w;
        if (st.pos == mp3_len)
            chan_finish(BL_CH_AUDIO, st.gen);
    }
    if (li.len && test_ticks >= li.due) {
        int w = chan_write(BL_CH_LIST, li.gen, (uint8_t *)li.text + li.done, li.len - li.done);
        if (w > 0)
            li.done += (uint32_t)w;
        if (li.done == li.len)
            chan_finish(BL_CH_LIST, li.gen), li.len = 0;
    }
    if (event[0]) {
        char m[48];
        memcpy(m, event, sizeof m);
        event[0] = 0;
        CHECK(replay_link_event(m));
    }
    if (test_ticks % 4 == 0) {               /* ~250 échanges par seconde */
        uint32_t g;
        bool asked = replay_link_grant(&g);
        uint8_t in[BL_PCM_BYTES];
        bool has = modem_has;
        memcpy(in, modem_pkt, sizeof in);
        if (asked && !lost())
            chan_grant(g);
        modem_has = chan_fill(modem_pkt);
        if (has && !lost())
            replay_link_receive(in);
    }
    replay_link_poll();
    if (replay_audio_active() && test_ticks % 5 == 0)
        replay_audio_pump();
    out_acc += 48;
    uint32_t take = (uint32_t)out_acc;
    out_acc -= take;
    if (level < take)
        silence_ms++;
    level -= take < level ? take : level;
}
static void run(uint32_t ms) { while (ms--) tick(); }

static replay_status_t s;
static replay_stats_t k;
#define GET() (replay_get(&s), replay_stats(&k))

static void test_play(void)
{
    replay_item_t it = {.id = 1, .start = 1, .dur_s = mp3_len / 16000 + 9, .title = "essai"};
    uint32_t dur = mp3_len / 16000;
    printf("lecture d'un fichier de %u s\n", dur);
    replay_play(&it, "FRANCE INTER");
    GET();
    CHECK(s.state == REPLAY_STARTING && s.pos_s == 0);
    run(1500);
    GET();
    CHECK(s.state == REPLAY_PLAYING);
    CHECK(s.dur_s == dur);                    /* durée vraie, et non celle annoncée */
    silence_ms = 0;
    uint32_t w0 = written, t0 = test_ticks;
    run(10000);
    GET();
    CHECK(silence_ms == 0 && k.underruns == 0 && k.bad_frames <= 1);
    CHECK(abs((int)(written - w0) - (int)(test_ticks - t0) * 48) < 3000);
    CHECK(s.pos_s >= 10 && s.pos_s <= 12);
    printf("   position %u s après 11,5 s, avance %u s, niveau %.0f, sauts %u\n", s.pos_s, s.ahead_s, sqrt(energy / written), jumps);

    /* avancer dans l'avance déjà reçue, puis reculer dans ce qui vient d'être joué : sans demande */
    int cmds = n_sent;
    replay_seek(25);
    run(300);
    GET();
    CHECK(s.pos_s == 25 && s.state == REPLAY_PLAYING && n_sent == cmds);
    replay_seek(3);
    run(300);
    GET();
    CHECK(s.pos_s == 3 && s.state == REPLAY_PLAYING && n_sent == cmds);

    /* pause : le son s'arrête, la position ne bouge plus */
    replay_pause(true);
    run(500);
    GET();
    uint32_t p = s.pos_s;
    CHECK(s.state == REPLAY_PAUSED && level == 0);
    run(120000);
    GET();
    CHECK(s.pos_s == p);
    replay_pause(false);
    run(500);
    GET();
    CHECK(s.state == REPLAY_PLAYING);

    /* loin devant : nouvelle demande */
    replay_seek(dur - 40);
    CHECK(n_sent == cmds + 1);
    run(1000);
    GET();
    printf("   saut lointain : %u s demandés, %u s joués, commande « %s »\n", dur - 40, s.pos_s, sent[(n_sent - 1) % 64]);
    CHECK(s.state == REPLAY_PLAYING && s.pos_s >= dur - 40 && s.pos_s <= dur - 38);

    /* fin : la radio reprend d'elle-même */
    uint32_t e = s.end_seq;
    run(45000);
    GET();
    CHECK(s.state == REPLAY_OFF && s.end_seq == e + 1 && !replay_active());

    /* au-delà de la fin */
    replay_play(&it, "");
    run(2000);
    replay_seek(100000);
    run(5000);
    GET();
    CHECK(s.state == REPLAY_OFF && s.end_seq == e + 2);
}

static void test_trouble(void)
{
    replay_item_t it = {.id = 1, .dur_s = 100};
    printf("réseau coupé 50 s : l'avance doit suffire\n");
    loss = 20;
    uint32_t u = k.underruns;
    replay_play(&it, "");
    run(30000);
    net_down_ = true;
    silence_ms = 0;
    run(50000);
    GET();
    CHECK(silence_ms == 0 && s.state == REPLAY_PLAYING && k.underruns == u);
    printf("   avance restante %u s\n", s.ahead_s);
    printf("puis coupé pour de bon : attente, puis abandon\n");
    run(30000);
    GET();
    CHECK(s.state == REPLAY_STARTING && k.underruns == u + 1);
    uint32_t f = s.fail_seq;
    run(62000);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f + 1 && !strcmp(s.error, "Réseau Wi-Fi injoignable"));
    net_down_ = false;
    printf("Wi-Fi tout juste suffisant (24 Ko/s)\n");
    net_bytes_ms = 24;
    replay_play(&it, "");
    run(3000);
    silence_ms = 0;
    run(40000);
    GET();
    CHECK(silence_ms == 0 && s.state == REPLAY_PLAYING);
    net_bytes_ms = 60;
    it.id = 666;
    replay_play(&it, "");
    run(100);
    GET();
    CHECK(s.state == REPLAY_OFF && !strcmp(s.error, "Liste périmée, rouvrez la journée"));
    modem_absent = true;
    replay_play(&it, "");
    GET();
    CHECK(s.state == REPLAY_OFF);
    modem_absent = false;
    loss = 0;
}

static void test_lists(void)
{
    replay_list_t l;
    replay_item_t a, b;
    printf("catalogue\n");
    CHECK(replay_has_catalog(0xF201, "FRANCE INTER") && replay_has_catalog(0xF405, "ICI PROVENCE"));
    CHECK(!replay_has_catalog(0xF204, "FIP") && !replay_has_catalog(0xF211, "RTL") && !replay_has_catalog(0xF999, "ICI "));
    n_sent = 0;
    replay_open_day(0xF201, "FRANCE INTER", 0);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_LOADING && l.count == 0 && l.day == 0 && !l.show);
    run(3200);
    replay_list(&l);
    CHECK(l.count > 0 && l.state == REPLAY_LIST_LOADING);       /* la première tranche s'affiche seule */
    run(30000);
    replay_list(&l);
    /* 5 h → 18 h 30 : tranches de 5, 8, 11, 14 et 17 h ; la dernière va jusqu'à l'heure entamée */
    printf("   aujourd'hui : %d demandes, %u émissions, %u sans réécoute ; première « %s »\n", n_sent, l.count, l.hidden, sent[0]);
    CHECK(l.state == REPLAY_LIST_READY && n_sent == 5 && l.count == 28 && l.hidden == 14);
    for (int i = 0; i + 1 < l.count; i++) {
        replay_item(i, &a), replay_item(i + 1, &b);
        CHECK(a.start > b.start);
    }
    CHECK(!replay_item(l.count, &a) && !replay_item(-1, &a));
    CHECK(b.start == replay_day_start(0));

    n_sent = 0;
    replay_open_day(0xF405, "ICI PROVENCE", 1);
    run(40000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && n_sent == 7 && l.count == 48 && strstr(sent[0], "FRANCEBLEU_PROVENCE"));
    for (int i = 0; i + 1 < l.count; i++) {
        replay_item(i, &a), replay_item(i + 1, &b);
        CHECK(a.start < b.start);
    }
    n_sent = 0;
    replay_open_day(0xF201, "FRANCE INTER", 0);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 28 && n_sent == 0);     /* gardée */

    /* épisodes, pages suivantes, retour */
    replay_item(3, &a);
    replay_open_show(&a);
    run(4000);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_READY && l.count == 20 && l.more && !strcmp(l.show_name, a.show));
    replay_item(0, &b);
    CHECK(!strcmp(b.show, a.show) && !b.has_show);
    replay_more();
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_LOADING && l.count == 20);
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 40 && !l.more);
    replay_close_show();
    replay_list(&l);
    CHECK(!l.show && l.count == 28);

    /* changer de journée en pleine réception, puis revenir : la suite reprend */
    n_sent = 0;
    replay_open_day(0xF201, "FRANCE INTER", 2);
    run(7500);
    replay_open_day(0xF201, "FRANCE INTER", 3);
    run(500);
    replay_open_day(0xF201, "FRANCE INTER", 2);
    run(40000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 48 && l.hidden == 24);
    printf("   journée interrompue et reprise : %d demandes\n", n_sent);

    /* échec, puis nouvel essai */
    api_fail = "WIFI";
    replay_open_day(0xF202, "FRANCE CULTURE", 0);
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && !strcmp(l.error, "Réseau Wi-Fi injoignable"));
    api_fail = NULL;
    replay_more();
    run(30000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 28);

    /* trente journées : les places tournent, sans erreur */
    for (int d = 0; d < REPLAY_DAYS + 3; d++) {
        replay_open_day(0xF203, "FRANCE MUSIQUE", d);
        run(40000);
        replay_list(&l);
        CHECK(l.state == REPLAY_LIST_READY && l.count >= 28);
    }
    /* modem redémarré : tout est à redemander */
    CHECK(!replay_link_event("HELLO bt_modem 0.5.0 cablage A"));
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0);
    /* modem absent : réponse rapide */
    modem_absent = true;
    replay_open_day(0xF201, "FRANCE INTER", 5);
    run(5000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED);
    modem_absent = false;

    /* changements d'heure : la journée fait 23 ou 25 h */
    utc0 = 1792922400 - test_ticks / 1000;   /* dimanche 25 octobre 2026, 11 h : heure d'hiver depuis 3 h */
    CHECK(replay_day_start(0) - replay_day_start(1) == 25 * 3600);
    utc0 = 1774774800 - test_ticks / 1000;   /* dimanche 29 mars 2026, 11 h : heure d'été */
    CHECK(replay_day_start(0) - replay_day_start(1) == 23 * 3600);
    utc0 = 1797382800 - test_ticks / 1000;   /* 2 h du matin : on est encore la veille */
    CHECK((int64_t)replay_day_start(0) == 1797382800 - 21 * 3600);
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    mp3_len = (uint32_t)ftell(f);
    rewind(f);
    mp3 = malloc(mp3_len);
    mp3_len = (uint32_t)fread(mp3, 1, mp3_len, f);
    fclose(f);
    chan_init(BL_CH_AUDIO, ring0, sizeof ring0);
    chan_init(BL_CH_LIST, ring1, sizeof ring1);
    replay_init();
    replay_link_up(true);
    test_play();
    test_trouble();
    test_lists();
    printf(fails ? "%d échecs\n" : "replay : tout passe\n", fails);
    return fails != 0;
}
