/* Essai sur le poste du replay complet côté radio : lecteur et catalogue (firmware/App/replay),
 * reliés au vrai canal de données du modem (esp32/main/chan.c). Le « modem » d'essai lit un MP3
 * dans un fichier, à un débit et avec des pannes choisis ; la « sortie audio » consomme 48 000
 * trames par seconde de temps simulé.
 *
 *   test_player <fichier.mp3> [fichier.aac…] [--direct <fichier> <M ou A> <durée en secondes>]…
 *               [--muet <fichier> <durée en secondes>]…
 *
 * Le MP3 : sans en-tête ID3, 128 kbit/s. Les « --direct » sont écoutés comme des radios en ligne,
 * au rythme du son : des fichiers fabriqués (22 et 24 kHz, HE-AAC), ou de vrais flux captés. Les
 * « --muet » sont des flux que le poste ne sait pas décoder (MPEG couche II), annoncés comme du MP3.
 * Le lecteur est compilé avec RP_LIVE_START : les compteurs d'un direct y repassent par zéro au bout
 * de quelques secondes, comme ils le feraient après des jours d'écoute.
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
#include "storage_backend.h"
#include "webradio.h"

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

/* ------------------------------------------------ mémoire permanente */
static uint8_t stored[8][8192];
static size_t stored_len[8];
static int store_writes;
size_t storage_read(store_key_t key, void *buf, size_t max)
{
    size_t n = stored_len[key] < max ? stored_len[key] : max;
    memcpy(buf, stored[key], n);
    return n;
}
bool storage_write(store_key_t key, const void *buf, size_t len)
{
    if (len > sizeof stored[0])
        return false;
    memcpy(stored[key], buf, len);
    stored_len[key] = len;
    store_writes++;
    return true;
}

/* ------------------------------------------------ décodeur AAC de la radio */
/* Sa mémoire est comptée : un seul décodeur ouvert à la fois, et tout est rendu à la fin */
static size_t faad_live, faad_peak;
static int faad_blocks, dab_releases;
void *faad_port_malloc(size_t n)
{
    size_t *q = malloc(n + 16);
    q[0] = n;
    faad_live += n;
    faad_blocks++;
    if (faad_live > faad_peak)
        faad_peak = faad_live;
    return q + 2;
}
void faad_port_free(void *v)
{
    if (!v)
        return;
    size_t *q = (size_t *)v - 2;
    faad_live -= q[0];
    faad_blocks--;
    free(q);
}
/* le décodeur du direct rend sa mémoire avant que celui du replay s'ouvre */
void radio_aac_release(void) { dab_releases++; }

/* ------------------------------------------------ modem d'essai */
static uint8_t *mp3;
static uint32_t mp3_len;
/* Le fichier joué : MP3 à 128 kbit/s, ou flux AAC tel que le modem l'envoie (trames ADTS), dont on
 * connaît alors le début de chaque trame : une écoute commence toujours sur l'une d'elles */
static uint32_t media_rate = 16000, *aac_at, aac_frames, aac_hz;
static bool media_aac, info_lost;        /* info_lost : l'annonce du modem (« RP INFO ») se perd */
static uint32_t media_pos(uint32_t sec)
{
    if (!media_aac)
        return sec * 16000;
    uint64_t f = (uint64_t)sec * aac_hz / 1024;
    return f < aac_frames ? aac_at[f] : mp3_len;
}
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
static char find_q[48];
static bool modem_old;
static char url_in[160], url_asked[160];     /* adresse reçue par morceaux ; celle de la dernière liste par adresse */
static int url_drop;                         /* 1 : la suite de l'adresse se perd ; 2 : toute l'adresse */

/* Radio en ligne. Le modem d'essai donne le fichier comme un serveur de direct : une bouffée de
 * départ, puis le rythme du son. Si l'auditeur prend trop de retard (pause, réseau coupé), le
 * serveur raccroche ; le flux rouvert reprend au direct, en plein milieu d'une trame. */
#define LIVE_BURST_MS 4000u
#define LIVE_QUEUE_MS 20000u
static struct {
    bool on;
    uint32_t t0, start, reconnects;
} lv;
static char wurl_in[WEBRADIO_URL_MAX], wurl_asked[WEBRADIO_URL_MAX];
static int wurl_drop;                        /* nombre de demandes dont la suite de l'adresse se perd */
static const char *web_err;                  /* le module refuse la station : « FORMAT », « FILE »… */
static bool web_rate_hidden;                 /* le module ne connaît pas le débit du flux */
static uint32_t live_from;                   /* où commence le direct dans le fichier */
static int web_asks;                         /* demandes d'écoute reçues */

/* Vingt épisodes d'une émission, précédés de son adresse comme le fait le module 0.7.1 */
static void episodes(const char *url, const char *cursor, unsigned gen)
{
    li.len = 0;
    int page = !strcmp(cursor, "-") ? 0 : 1;
    if (!modem_old)
        li.len += (uint32_t)sprintf(li.text + li.len, "U\t%s\n", url);
    for (int i = 0; i < 20; i++)
        li.len += (uint32_t)sprintf(li.text + li.len, "I\t%u\t%lu\t%u\t1\t\tÉpisode %d\n", next_id++,
                                    (unsigned long)(utc0 - 86400 * (page * 20 + i)), 3000, page * 20 + i);
    li.len += (uint32_t)sprintf(li.text + li.len, "N\t2\t%s\n", page ? "" : "MjA=");
    li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
    chan_open(BL_CH_LIST, li.gen);
}

bool btlink_send(const char *t)
{
    if (modem_absent)
        return false;
    snprintf(sent[n_sent++ % 64], 48, "%s", t);
    CHECK(strlen(t) < BL_MSG_MAX);
    unsigned gen, h;
    unsigned long id, sec, a;
    char s[32], c[24];
    if (modem_old && !strncmp(t, "RP W", 4)) {
        /* module d'avant la 0.11.0 : il ne connaît pas les radios en ligne, et ne répond rien */
    } else if (!strncmp(t, "RP W= ", 6) || !strncmp(t, "RP W+ ", 6)) {
        if (wurl_drop && t[4] == '+')
            return true;
        size_t n = t[4] == '=' ? 0 : strlen(wurl_in);
        snprintf(wurl_in + n, sizeof wurl_in - n, "%s", t + 6);
    } else if (sscanf(t, "RP WPLAY %u %u", &h, &gen) == 2) {
        web_asks++;
        st.gen = (uint8_t)gen;
        st.on = lv.on = false;
        chan_open(BL_CH_AUDIO, st.gen);
        if (strlen(wurl_in) != h) {
            snprintf(event, sizeof event, "RP ERR %u GONE", gen);
            if (wurl_drop)
                wurl_drop--;
        } else if (web_err) {
            snprintf(event, sizeof event, "RP ERR %u %s", gen, web_err);
        } else {
            snprintf(wurl_asked, sizeof wurl_asked, "%s", wurl_in);
            st.on = lv.on = true;
            st.pos = lv.start = live_from;
            lv.t0 = test_ticks;
            if (!info_lost)
                snprintf(event, sizeof event, "RP INFO %u 0 %lu%s", gen, web_rate_hidden ? 0ul : (unsigned long)media_rate,
                         media_aac ? " A" : "");
        }
        wurl_in[0] = 0;         /* comme le vrai module : l'adresse ne sert qu'une fois */
    } else if (sscanf(t, "RP WFIND %u", &gen) == 1 || sscanf(t, "RP WTOP %2s %u", s, &gen) == 2) {
        /* annuaire : quatre-vingts stations, dont une sur dix n'est pas lisible ; « FIP Essai » une sur quatre */
        bool top = t[4] == 'T';
        int n = 0, hidden = 0;
        li.len = 0;
        for (int i = 0; i < 80 && !api_fail; i++) {
            char name[48];
            snprintf(name, sizeof name, "%s %d", i % 4 ? "Radio Essai" : "FIP Essai", i);
            if (!top && !strstr(name, find_q))
                continue;
            if (i % 10 == 9) {
                hidden++;
                continue;
            }
            if (n++ >= 60)
                continue;
            li.len += (uint32_t)sprintf(li.text + li.len, "W\t%c\t%d\t%s\t%s\thttps://flux.example/station-%d\n", i % 2 ? 'A' : 'M',
                                        64 + i, i % 7 ? "FR" : "BE", name, i);
        }
        if (!top && !strcmp(find_q, "longue")) {
            /* une adresse trop longue pour la radio, puis une station normale : la ligne est jetée entière */
            li.len += (uint32_t)sprintf(li.text + li.len, "W\tM\t128\tFR\tTrop longue\thttps://flux.example/");
            for (int i = 0; i < 400; i++)
                li.text[li.len++] = 'x';
            li.len += (uint32_t)sprintf(li.text + li.len, "\nW\tM\t128\tFR\tJuste après\thttps://flux.example/apres\n");
            n++;
        }
        if (api_fail)
            li.len = (uint32_t)sprintf(li.text, "E\t%s\n", api_fail);
        else
            li.len += (uint32_t)sprintf(li.text + li.len, "N\t%d\t%s\n", hidden, n > 60 ? "+" : "");
        li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
        chan_open(BL_CH_LIST, li.gen);
    } else if (sscanf(t, "RP PLAY %lu %lu %u", &id, &sec, &gen) == 3) {
        lv.on = false;
        st.gen = (uint8_t)gen;
        st.pos = media_pos((uint32_t)sec);
        st.on = true;
        chan_open(BL_CH_AUDIO, st.gen);
        if (id == 666)
            snprintf(event, sizeof event, "RP ERR %u GONE", gen);
        else if (!info_lost)
            snprintf(event, sizeof event, "RP INFO %u %lu %lu%s", gen, (unsigned long)mp3_len, (unsigned long)media_rate,
                     media_aac ? " A" : "");
        if (id == 666)
            st.on = false;
    } else if (!strcmp(t, "RP STOP") || !strcmp(t, "RP OFF")) {
        st.on = lv.on = false;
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
    } else if (modem_old && (!strncmp(t, "RP FQ ", 6) || !strncmp(t, "RP FIND ", 8))) {
        /* modem d'avant la version 0.7.0 : « ERR commande inconnue », et rien d'autre */
    } else if (!strncmp(t, "RP FQ ", 6)) {
        snprintf(find_q, sizeof find_q, "%s", t + 6);
    } else if (sscanf(t, "RP FIND %31s %u", s, &gen) == 2) {
        /* le modem lit la liste des émissions par pages : les trouvées partent au fil de l'eau */
        li.len = 0;
        int found = 0;
        for (int i = 0; i < 300 && !(api_fail && i == 150); i++) {
            char name[40];
            snprintf(name, sizeof name, "%s numéro %d", i % 3 ? "Histoire" : "Chronique", i);
            if (strstr(name, find_q) && found < 60) {
                li.len += (uint32_t)sprintf(li.text + li.len, "S\t%u\t%s\n", next_id++, name);
                found++;
            }
            if (i % 100 == 99)
                li.len += (uint32_t)sprintf(li.text + li.len, "P\t%d\n", i + 1);
        }
        if (api_fail)
            li.len += (uint32_t)sprintf(li.text + li.len, "E\t%s\n", api_fail);
        else
            li.len += (uint32_t)sprintf(li.text + li.len, "N\t0\t%s\n", found == 60 ? "+" : "");
        li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
        chan_open(BL_CH_LIST, li.gen);
    } else if (modem_old && (!strncmp(t, "RP U", 4) || !strncmp(t, "RP SHOWU ", 9))) {
        /* module d'avant la 0.7.1 : il ne connaît pas les émissions désignées par leur adresse */
    } else if (!strncmp(t, "RP U= ", 6) || !strncmp(t, "RP U+ ", 6)) {
        if (url_drop == 2 || (url_drop && t[4] == '+'))
            return true;
        size_t n = t[4] == '=' ? 0 : strlen(url_in);
        snprintf(url_in + n, sizeof url_in - n, "%s", t + 6);
    } else if (sscanf(t, "RP SHOWU %u %23s %u", &h, c, &gen) == 3) {
        if (strlen(url_in) == h) {
            snprintf(url_asked, sizeof url_asked, "%s", url_in);
            episodes(url_in, c, gen);
        } else {
            li.len = (uint32_t)sprintf(li.text, "E\tGONE\n");
            li.done = 0, li.due = test_ticks + api_ms, li.gen = (uint8_t)gen;
            chan_open(BL_CH_LIST, li.gen);
        }
        url_in[0] = 0;          /* comme le vrai modem : l'adresse ne sert qu'une fois */
    } else if (sscanf(t, "RP SHOW %lu %23s %u", &id, c, &gen) == 3) {
        /* l'adresse de l'émission dépend du numéro de l'élément : 5003 → …/emission-5003 */
        char url[64];
        snprintf(url, sizeof url, "https://www.radiofrance.fr/franceinter/podcasts/emission-%lu", id);
        episodes(url, c, gen);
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
    if (st.on && lv.on && !net_down_) {
        /* ce que le serveur a produit pour nous depuis la connexion, bouffée de départ comprise */
        uint64_t edge = lv.start + (uint64_t)(test_ticks - lv.t0 + LIVE_BURST_MS) * media_rate / 1000;
        if (edge - st.pos > (uint64_t)LIVE_QUEUE_MS * media_rate / 1000) {
            lv.reconnects++;
            lv.start = st.pos = (uint32_t)edge - LIVE_BURST_MS * media_rate / 1000 + 211;
            lv.t0 = test_ticks;
        } else {
            /* un direct ne finit pas : arrivé au bout du fichier d'essai, il repart de son début */
            uint32_t off = st.pos % mp3_len;
            uint32_t n = (uint32_t)edge - st.pos < net_bytes_ms ? (uint32_t)edge - st.pos : net_bytes_ms;
            if (n > mp3_len - off)
                n = mp3_len - off;
            int w = n ? chan_write(BL_CH_AUDIO, st.gen, mp3 + off, n) : 0;
            if (w > 0)
                st.pos += (uint32_t)w;
        }
    } else if (st.on && !lv.on && !net_down_) {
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

/* Le module redémarre : il l'annonce par « PROBE », une fois, quand il établit la liaison, puis se
 * présente. Aucun des deux messages n'est gardé pour lui par le replay. */
static void restart(const char *version)
{
    char hello[48];
    snprintf(hello, sizeof hello, "HELLO bt_modem %s cablage A", version);
    CHECK(!replay_link_event("PROBE us 19:16.2 22:5.7"));
    CHECK(!replay_link_event(hello));
}

/* La liaison saute un instant et revient, comme à chaque démarrage du Wi-Fi du module : la radio la
 * déclare perdue, la retrouve, et le module, qui n'a pas redémarré, se présente de nouveau. */
static void blip(const char *version)
{
    char hello[48];
    snprintf(hello, sizeof hello, "HELLO bt_modem %s cablage A", version);
    replay_link_up(false);
    replay_link_up(true);
    CHECK(!replay_link_event(hello));
}

static void test_play(void)
{
    replay_item_t it = {.id = 1, .start = 1, .dur_s = mp3_len / media_rate + 9, .title = "essai"};
    uint32_t dur = mp3_len / media_rate;
    printf("lecture d'un fichier %s de %u s\n", media_aac ? "AAC" : "MP3", dur);
    GET();
    uint32_t under0 = k.underruns, bad0 = k.bad_frames, jumps0 = jumps;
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
    CHECK(silence_ms == 0 && k.underruns == under0 && k.bad_frames <= bad0 + 1);
    CHECK(abs((int)(written - w0) - (int)(test_ticks - t0) * 48) < 3000);
    CHECK(s.pos_s >= 10 && s.pos_s <= 12);
    printf("   position %u s après 11,5 s, avance %u s, niveau %.0f, sauts %u\n", s.pos_s, s.ahead_s, sqrt(energy / written), jumps - jumps0);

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

    /* Épisodes enchaînés (replay_hold_end) : à la fin, le lecteur garde la main, en silence, une seule fin
     * annoncée ; l'épisode suivant part sans que le direct reprenne entre les deux */
    replay_play(&it, "FRANCE INTER");
    replay_hold_end(true);
    run(1500);
    replay_seek(dur - 6);
    run(1000);
    GET();
    e = s.end_seq;
    run(20000);
    GET();
    CHECK(s.ended && s.end_seq == e + 1 && replay_active() && s.state == REPLAY_STARTING);
    run(5000);
    GET();
    CHECK(s.ended && s.end_seq == e + 1 && replay_active());
    replay_item_t it2 = it;
    it2.id = 2;
    replay_play(&it2, "FRANCE INTER");
    GET();
    CHECK(!s.ended && replay_active() && s.item.id == 2);
    run(1500);
    GET();
    CHECK(s.state == REPLAY_PLAYING);
    /* replay_play a remis le choix à faux : sans nouvelle demande, la fin rend le son au direct */
    replay_seek(dur - 6);
    run(20000);
    GET();
    CHECK(s.state == REPLAY_OFF && !s.ended && !replay_active() && s.end_seq == e + 2);
    /* Fin tenue sans épisode suivant : le direct reprend seul au bout de 100 s, pause non comptée */
    replay_play(&it, "FRANCE INTER");
    replay_hold_end(true);
    run(1500);
    replay_seek(dur - 6);
    run(20000);
    GET();
    CHECK(s.ended && replay_active());
    replay_pause(true);
    run(150000);
    GET();
    CHECK(s.ended && replay_active() && s.state == REPLAY_PAUSED);
    replay_pause(false);
    run(60000);
    GET();
    CHECK(s.ended && replay_active());
    run(41000);
    GET();
    CHECK(!s.ended && !replay_active() && s.state == REPLAY_OFF);
    /* Pendant la tenue, un retour en arrière fait réentendre la fin : elle revient, annoncée de nouveau */
    replay_play(&it, "FRANCE INTER");
    replay_hold_end(true);
    run(1500);
    replay_seek(dur - 6);
    run(20000);
    GET();
    e = s.end_seq;
    CHECK(s.ended);
    replay_seek(dur - 8);
    run(500);
    GET();
    CHECK(!s.ended && s.state != REPLAY_OFF);   /* l'AAC met un peu plus d'une demi-seconde à reprendre */
    run(20000);
    GET();
    CHECK(s.ended && s.end_seq == e + 1 && replay_active());
    replay_stop();
    /* Arrêt pendant la tenue : direct aussitôt, et le choix ne survit pas */
    replay_play(&it, "FRANCE INTER");
    replay_hold_end(true);
    run(1500);
    replay_seek(dur - 6);
    run(20000);
    replay_stop();
    GET();
    CHECK(!s.ended && !replay_active());
    replay_hold_end(true);      /* sans émission en cours : sans effet */
    replay_play(&it, "FRANCE INTER");
    run(1500);
    replay_seek(dur - 6);
    run(20000);
    GET();
    CHECK(s.state == REPLAY_OFF && !replay_active());
}

/* Le fichier joué devient le flux AAC donné (ADTS) */
static void use_aac(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        exit(2);
    fseek(f, 0, SEEK_END);
    mp3_len = (uint32_t)ftell(f);
    rewind(f);
    mp3 = malloc(mp3_len);
    mp3_len = (uint32_t)fread(mp3, 1, mp3_len, f);
    fclose(f);
    static const uint32_t hz[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000};
    aac_hz = hz[mp3[2] >> 2 & 15];
    aac_at = malloc((mp3_len / 8 + 1) * sizeof *aac_at);
    aac_frames = 0;
    for (uint32_t at = 0; at + 7 <= mp3_len;) {
        aac_at[aac_frames++] = at;
        at += (uint32_t)(mp3[at + 3] & 3) << 11 | (uint32_t)mp3[at + 4] << 3 | mp3[at + 5] >> 5;
    }
    media_aac = true;
    media_rate = (uint32_t)((uint64_t)mp3_len * aac_hz / ((uint64_t)aac_frames * 1024));
    faad_peak = faad_live;      /* le plus haut de cette émission, en lecture normale */
}

/* Émissions en AAC : ce que le module et la radio se disent, et ce qui se passe quand le flux est abîmé */
static void test_aac(void)
{
    replay_item_t it = {.id = 1, .start = 1, .title = "essai"};
    uint32_t dur = mp3_len / media_rate;

    /* Tout est rendu après une écoute : le décodeur du direct pourra rouvrir le sien */
    CHECK(dab_releases > 0);                    /* celui du direct avait cédé la place */
    replay_audio_release();
    CHECK(faad_live == 0 && faad_blocks == 0);
    printf("   mémoire du décodeur AAC : %zu octets au plus en lecture normale, tout est rendu\n", faad_peak);
    CHECK(faad_peak < 100000);                  /* sur ce Mac ; la carte, en 32 bits, en demande moins */

    /* L'annonce du modem se perd : le début du flux montre que c'est de l'AAC */
    printf("AAC sans que le modem le dise, puis flux abîmé\n");
    info_lost = true;
    uint32_t w0 = written;
    double e0 = energy;
    replay_play(&it, "");
    run(6000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.pos_s >= 4 && s.pos_s <= 6 && written - w0 > 4 * 48000);
    CHECK(sqrt((energy - e0) / (written - w0)) > 1000);
    info_lost = false;

    /* Des octets changés dans ce qui est encore devant : les trames touchées sont passées, la
     * suite s'entend, rien ne s'arrête */
    replay_stop();
    run(100);
    uint32_t seed = 3, hit = 0;
    for (uint32_t at = media_pos(20); at < media_pos(40); at += 700 + seed % 900) {
        seed = seed * 1664525u + 1013904223u;
        mp3[at] ^= (uint8_t)(1u << (seed >> 9 & 7));
        hit++;
    }
    /* un trou : des trames entières remplacées par n'importe quoi, puis des débuts de trame factices */
    for (uint32_t at = media_pos(45); at < media_pos(47); at++) {
        seed = seed * 1664525u + 1013904223u;
        mp3[at] = at % 97 == 0 ? 0xFF : at % 97 == 1 ? 0xF1 : (uint8_t)(seed >> 11);
    }
    replay_play(&it, "");
    run(2000);
    GET();
    uint32_t bad0 = k.bad_frames, w1 = written, t1 = test_ticks, j1 = jumps;
    silence_ms = 0;
    run(58000);
    GET();
    printf("   %u octets abîmés et deux secondes de bruit : %u trames passées, %u ms de silence, %u sauts du son, position %u s\n",
           hit, k.bad_frames - bad0, silence_ms, jumps - j1, s.pos_s);
    /* Une trame abîmée est passée, la suivante est jouée à sa place : le son ne s'arrête pas (l'avance
     * y pourvoit), et l'émission avance d'autant plus vite, de quelques secondes ici */
    CHECK(s.state == REPLAY_PLAYING && s.pos_s >= 60 && s.pos_s <= 75);
    CHECK(k.bad_frames - bad0 > 50 && k.bad_frames - bad0 < 800);
    CHECK(silence_ms == 0 && written - w1 > (test_ticks - t1) * 48 - 48000);

    /* Fin d'émission : la dernière trame est jouée, puis la radio reprend */
    replay_seek(dur - 5);
    uint32_t e = s.end_seq;
    run(12000);
    GET();
    CHECK(s.state == REPLAY_OFF && s.end_seq == e + 1);
    replay_audio_release();
    CHECK(faad_live == 0 && faad_blocks == 0);

    /* Ce que la radio dit au module : « RP CAP 1 » une fois après chaque présentation d'un module qui
     * sait chercher ces émissions (0.9.0 ou plus), jamais à un module plus ancien */
    int n0 = n_sent;
    replay_link_event("HELLO bt_modem 0.8.0 cablage A");
    replay_play(&it, "");
    run(200);
    replay_stop();
    run(100);
    bool said = false;
    for (int i = n0; i < n_sent; i++)
        said = said || !strncmp(sent[i % 64], "RP CAP", 6);
    CHECK(!said);
    n0 = n_sent;
    replay_link_event("HELLO bt_modem 0.9.0 cablage A");
    replay_play(&it, "");
    run(200);
    replay_stop();
    run(100);
    replay_play(&it, "");
    run(200);
    replay_stop();
    run(100);
    int caps = 0;
    for (int i = n0; i < n_sent; i++)
        caps += !strcmp(sent[i % 64], "RP CAP 1");
    CHECK(caps == 1 && !strcmp(sent[n0 % 64], "RP CAP 1"));
    replay_link_event("HELLO bt_modem 0.10.2 cablage A");       /* une présentation de plus : on le redit */
    replay_play(&it, "");
    run(200);
    replay_stop();
    for (int i = n0, c = 0; i < n_sent; i++)
        if (!strcmp(sent[i % 64], "RP CAP 1") && ++c == 2)
            caps = 2;
    CHECK(caps == 2);
    /* la liaison retombe et revient (le module a été éteint pour la veille, ou a repris une version
     * plus ancienne) : rien n'est dit avant qu'il se présente de nouveau */
    n0 = n_sent;
    replay_link_up(false);
    replay_link_up(true);
    replay_play(&it, "");
    run(200);
    replay_stop();
    run(100);
    caps = 0;
    for (int i = n0; i < n_sent; i++)
        caps += !strncmp(sent[i % 64], "RP CAP", 6);
    CHECK(caps == 0);
    replay_link_event("HELLO bt_modem 0.9.0 cablage A");
    replay_play(&it, "");
    run(200);
    replay_stop();
    run(100);
    for (int i = n0; i < n_sent; i++)
        caps += !strcmp(sent[i % 64], "RP CAP 1");
    CHECK(caps == 1);
    replay_audio_release();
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
    CHECK(s.state == REPLAY_OFF && !strcmp(s.error, "Liste périmée : touchez Réessayer"));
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
    restart("0.5.0");
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0 && !strcmp(l.error, "Liste périmée : touchez Réessayer"));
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

/* Poste du 26/12/2026 : « Liste périmée » à la première demande de replay. Le Wi-Fi du module démarre,
 * la liaison saute 0,2 s, le module se présente de nouveau, et la radio en concluait qu'il avait tout
 * oublié. Il n'a rien oublié : les listes restent, la demande en cours est refaite. */
static void test_blip(void)
{
    replay_list_t l;
    replay_item_t a, b;
    printf("liaison qui saute\n");
    utc0 = 1797442200 - test_ticks / 1000;      /* 18 h 30 : cinq tranches pour aujourd'hui */
    restart("0.14.1");
    /* pendant la réception d'une journée, dès la première tranche */
    n_sent = 0;
    replay_open_day(0xF206, "FRANCE INFO", 0);
    run(800);
    blip("0.14.1");
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_LOADING);
    run(40000);
    replay_list(&l);
    int asked = 0;
    for (int i = 0; i < n_sent && i < 64; i++)
        asked += !strncmp(sent[i], "RP DAY", 6);
    printf("   journée reçue malgré la coupure : %u émissions, %d demandes\n", l.count, asked);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 28 && l.hidden == 14 && asked == 6);
    for (int i = 0; i + 1 < l.count; i++) {
        replay_item(i, &a), replay_item(i + 1, &b);
        CHECK(a.start > b.start);               /* aucune tranche en double, aucune perdue */
    }
    /* au milieu d'une tranche, des émissions déjà arrivées : elles ne comptent pas deux fois */
    replay_open_day(0xF206, "FRANCE INFO", 1);
    run(3050);
    blip("0.14.1");
    run(60000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 48 && l.hidden == 24);
    for (int i = 0; i + 1 < l.count; i++) {
        replay_item(i, &a), replay_item(i + 1, &b);
        CHECK(a.start < b.start);
    }
    /* liste affichée, déjà reçue : elle reste, rien n'est redemandé, et ses numéros valent toujours */
    replay_item(5, &a);
    n_sent = 0;
    blip("0.14.1");
    replay_list(&l);
    replay_item(5, &b);
    asked = 0;
    for (int i = 0; i < n_sent && i < 64; i++)
        asked += !strncmp(sent[i], "RP DAY", 6);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 48 && asked == 0 && a.id == b.id && a.start == b.start);
    replay_play(&b, "FRANCE INFO");
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.item.id == a.id);
    /* la liaison saute pendant l'écoute : elle continue, la liste aussi */
    uint32_t f0 = s.fail_seq;
    blip("0.14.1");
    run(3000);
    GET();
    replay_list(&l);
    CHECK(s.state == REPLAY_PLAYING && s.fail_seq == f0 && l.state == REPLAY_LIST_READY && l.count == 48);
    replay_stop();
    run(200);
    /* épisodes : la coupure tombe pendant la deuxième page, qui n'est ni perdue ni doublée */
    replay_open_day(0xF206, "FRANCE INFO", 1);
    replay_item(3, &a);
    replay_open_show(&a);
    run(4000);
    replay_more();
    run(1000);
    blip("0.14.1");
    run(8000);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_READY && l.count == 40 && !l.more);
    for (int i = 0; i + 1 < l.count; i++) {
        replay_item(i, &a), replay_item(i + 1, &b);
        CHECK(a.start > b.start);
    }
    replay_close_show();
    /* un vrai redémarrage, lui, périme tout comme avant ; « Réessayer » recharge la journée */
    restart("0.14.1");
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0);
    replay_more();
    run(60000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 48);
    /* une version qui change sans « PROBE » (message perdu) : c'est un autre programme, donc un redémarrage */
    blip("0.14.2");
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0);
    restart("0.11.0");
}

/* Recherche par mots : les émissions trouvées s'affichent, chacune s'ouvre sur ses épisodes */
static void test_find(void)
{
    replay_list_t l;
    replay_item_t a, b;
    printf("recherche\n");
    utc0 = 1797442200 - test_ticks / 1000;
    replay_open_day(0xF201, "FRANCE INTER", 0);
    run(40000);
    n_sent = 0;
    replay_open_find(0xF201, "FRANCE INTER", "Chronique numéro 1");
    replay_list(&l);
    CHECK(l.find && !l.show && l.state == REPLAY_LIST_LOADING && l.count == 0 && !strcmp(l.query, "Chronique numéro 1"));
    CHECK(n_sent == 2 && !strcmp(sent[0], "RP FQ Chronique numéro 1") && !strncmp(sent[1], "RP FIND FRANCEINTER ", 20));
    run(4000);
    replay_list(&l);
    /* 12, 15, 18 et les numéros 102 à 198 qui se divisent par 3 */
    printf("   « %s » : %u émissions, %u passées en revue\n", l.query, l.count, l.scanned);
    CHECK(l.state == REPLAY_LIST_READY && l.find && l.count == 3 + 33 && l.scanned == 300 && !l.truncated && !l.more);
    CHECK(replay_item(0, &a) && !strcmp(a.title, "Chronique numéro 12") && a.has_show && a.id && !a.dur_s);
    /* une émission trouvée s'ouvre sur ses épisodes ; au retour, la recherche est encore là */
    replay_open_show(&a);
    run(4000);
    replay_list(&l);
    CHECK(l.show && !l.find && l.state == REPLAY_LIST_READY && l.count == 20 && !strcmp(l.show_name, "Chronique numéro 12"));
    CHECK(replay_item(0, &b) && !strcmp(b.show, "Chronique numéro 12") && !b.has_show && b.dur_s == 3000);
    n_sent = 0;
    replay_open_find(0xF201, "FRANCE INTER", "Chronique numéro 1");
    replay_list(&l);
    CHECK(l.find && l.state == REPLAY_LIST_READY && l.count == 36 && n_sent == 0);     /* gardée */
    /* trop de réponses : seules les premières viennent, et l'écran le dit */
    replay_open_find(0xF201, "FRANCE INTER", "Histoire");
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 60 && l.truncated);
    /* rien de trouvé */
    replay_open_find(0xF201, "FRANCE INTER", "Zèbre");
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 0 && !l.truncated && l.scanned == 300);
    /* le réseau tombe en route : ce qui est trouvé reste affiché, « Réessayer » refait la recherche */
    api_fail = "WIFI";
    replay_open_find(0xF201, "FRANCE INTER", "Chronique");
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 50 && l.error && strstr(l.error, "Wi-Fi"));
    api_fail = NULL;
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 60 && l.truncated);
    /* les épisodes demandés pendant qu'une recherche tourne l'interrompent ; elle est refaite au retour */
    replay_open_find(0xF201, "FRANCE INTER", "numéro 7");
    run(500);
    replay_open_show(&a);
    run(4000);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_READY);
    replay_open_find(0xF201, "FRANCE INTER", "numéro 7");
    run(4000);
    replay_list(&l);
    CHECK(l.find && l.state == REPLAY_LIST_READY && l.count == 11 && replay_item(0, &b) && !strcmp(b.title, "Histoire numéro 7"));
    /* la journée reprend sa place, sans rien redemander */
    n_sent = 0;
    replay_open_day(0xF201, "FRANCE INTER", 0);
    replay_list(&l);
    CHECK(!l.find && !l.show && l.state == REPLAY_LIST_READY && l.count > 0 && n_sent == 0);
    /* un modem ancien ne connaît pas la recherche : pas de réponse, la liste finit en échec */
    modem_old = true;
    replay_open_find(0xF201, "FRANCE INTER", "ancien");
    run(90000);
    replay_list(&l);
    CHECK(l.find && l.state == REPLAY_LIST_FAILED && l.count == 0);
    modem_old = false;
}

/* Émissions favorites : gardées par la radio, rouvertes par leur adresse */
static void test_favs(void)
{
    replay_list_t l;
    replay_item_t a, b;
    replay_fav_t f;
    char url[REPLAY_URL_MAX];
    printf("favoris\n");
    utc0 = 1797442200 - test_ticks / 1000;
    CHECK(replay_fav_count() == 0 && !replay_fav_get(0, &f) && !replay_fav_is(""));
    /* les épisodes d'une émission arrivent avec son adresse */
    replay_open_day(0xF201, "FRANCE INTER", 0);
    run(40000);
    CHECK(replay_item(3, &a));
    replay_open_show(&a);
    replay_list(&l);
    CHECK(l.show && !l.show_url[0]);                 /* pas encore connue : pas de touche « Favori » */
    run(4000);
    replay_list(&l);
    snprintf(url, sizeof url, "https://www.radiofrance.fr/franceinter/podcasts/emission-%lu", (unsigned long)a.id);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20 && !strcmp(l.show_url, url));
    /* ajoutée, écrite aussitôt, relue telle quelle ; une seconde fois ne la double pas */
    store_writes = 0;
    CHECK(replay_fav_add(l.show_name, "FRANCE INTER", l.show_url) && replay_fav_is(url) && replay_fav_count() == 1);
    CHECK(replay_fav_add(l.show_name, "FRANCE INTER", l.show_url) && replay_fav_count() == 1 && store_writes == 2);
    CHECK(replay_fav_get(0, &f) && !strcmp(f.title, a.show) && !strcmp(f.station, "FRANCE INTER") && !strcmp(f.url, url));
    CHECK(stored_len[STORE_FAVS] == 16 + 4 + sizeof f);      /* une seule émission écrite, pas la table entière */
    CHECK(!replay_fav_add("Sans adresse", "FRANCE INTER", "") && !replay_fav_add("", "FRANCE INTER", "https://x"));
    /* la liste est bornée, et retirer une émission referme le rang */
    char u[REPLAY_URL_MAX], longue[REPLAY_URL_MAX + 8];
    for (int i = 1; i < REPLAY_FAVS_MAX; i++) {
        snprintf(u, sizeof u, "https://www.radiofrance.fr/franceculture/podcasts/numero-%d", i);
        CHECK(replay_fav_add("Autre émission", "FRANCE CULTURE", u));
    }
    CHECK(replay_fav_count() == REPLAY_FAVS_MAX && !replay_fav_add("De trop", "FIP", "https://www.radiofrance.fr/fip/x"));
    memset(longue, 'a', sizeof longue - 1);
    longue[sizeof longue - 1] = 0;
    replay_fav_remove("https://www.radiofrance.fr/franceculture/podcasts/numero-1");
    CHECK(replay_fav_count() == REPLAY_FAVS_MAX - 1 && !replay_fav_add("Trop longue", "FIP", longue));
    CHECK(replay_fav_get(1, &f) && strstr(f.url, "numero-2") && replay_fav_get(0, &f) && !strcmp(f.url, url));
    replay_fav_remove("https://inconnue");
    CHECK(replay_fav_count() == REPLAY_FAVS_MAX - 1);

    /* ouverte depuis les favoris alors que ses épisodes sont encore en mémoire : rien n'est redemandé */
    replay_open_day(0xF202, "FRANCE CULTURE", 0);
    run(40000);
    n_sent = 0;
    replay_open_fav(&f);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_READY && l.count == 20 && n_sent == 0 && !strcmp(l.show_url, url));
    /* une autre, jamais ouverte : son adresse part par morceaux de 40 caractères, puis la demande */
    replay_fav_t g = {.title = "La Série documentaire", .station = "FRANCE CULTURE",
                      .url = "https://www.radiofrance.fr/franceculture/podcasts/lsd-la-serie-documentaire"};
    n_sent = 0;
    url_asked[0] = 0;
    replay_open_fav(&g);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_LOADING && !strcmp(l.show_name, g.title) && !strcmp(l.show_url, g.url));
    CHECK(n_sent == 3 && !strcmp(sent[0], "RP U= https://www.radiofrance.fr/franceculture") &&
          !strcmp(sent[1], "RP U+ /podcasts/lsd-la-serie-documentaire") && !strncmp(sent[2], "RP SHOWU 75 - ", 14));
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20 && l.more && !strcmp(url_asked, g.url));
    CHECK(replay_item(0, &b) && !strcmp(b.show, g.title) && !b.has_show && b.dur_s == 3000);
    /* épisodes plus anciens : par l'adresse encore, avec la suite */
    n_sent = 0;
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 40 && !l.more && n_sent == 3 && !strncmp(sent[2], "RP SHOWU 75 MjA= ", 17));
    /* un morceau d'adresse perdu en route : le modem refuse, « Réessayer » la renvoie entière */
    replay_fav_t h = {.title = "Sur les épaules de Darwin", .station = "FRANCE INTER",
                      .url = "https://www.radiofrance.fr/franceinter/podcasts/sur-les-epaules-de-darwin"};
    url_drop = 1;
    replay_open_fav(&h);
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0);
    url_drop = 0;
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20 && !strcmp(url_asked, h.url));
    /* toute l'adresse perdue, et la précédente avait la même longueur : le modem ne la ressert pas */
    replay_fav_t h2 = {.title = "Sur les épaules de Newton", .station = "FRANCE INTER",
                       .url = "https://www.radiofrance.fr/franceinter/podcasts/sur-les-epaules-de-newton"};
    CHECK(strlen(h2.url) == strlen(h.url));
    url_drop = 2;
    url_asked[0] = 0;
    replay_open_fav(&h2);
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_FAILED && l.count == 0 && !url_asked[0]);
    url_drop = 0;
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20 && !strcmp(url_asked, h2.url));
    /* le modem redémarre : ses numéros ne valent plus rien, l'émission se redemande par son adresse,
     * qu'elle soit venue des favoris ou d'une journée */
    restart("0.7.1");
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_FAILED && l.count == 0);
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20);
    replay_open_day(0xF201, "FRANCE INTER", 0);
    run(40000);
    CHECK(replay_item(2, &a));
    replay_open_show(&a);
    run(4000);
    replay_list(&l);
    snprintf(url, sizeof url, "%s", l.show_url);
    CHECK(l.state == REPLAY_LIST_READY && url[0]);
    restart("0.7.1");
    n_sent = 0;
    url_asked[0] = 0;
    replay_more();
    run(4000);
    replay_list(&l);
    CHECK(l.state == REPLAY_LIST_READY && l.count == 20 && !strcmp(url_asked, url) && !strncmp(sent[0], "RP U= ", 6));
    /* module d'avant la 0.7.1 : pas d'adresse, donc pas de touche « Favori » ; le reste marche */
    modem_old = true;
    replay_open_day(0xF201, "FRANCE INTER", 1);
    run(40000);
    CHECK(replay_item(1, &a));
    a.show[0] = 'Z';                                 /* une émission pas encore en mémoire */
    replay_open_show(&a);
    run(4000);
    replay_list(&l);
    CHECK(l.show && l.state == REPLAY_LIST_READY && l.count == 20 && !l.show_url[0]);
    modem_old = false;
}

/* ------------------------------------------------ radios en ligne */

static const webradio_t inter = {.name = "France Inter", .country = "FR", .codec = 'M', .kbps = 128,
                                 .url = "https://icecast.radiofrance.fr/franceinter-midfi.mp3?source=annuaire&essai=0123456789abcdef"};

/* Adresse reconstituée d'après les messages « RP W= », « RP W+ » envoyés depuis le rang `from` ;
 * retourne le rang du « RP WPLAY » qui les suit, -1 s'il n'y en a pas */
static int sent_url(int from, char *url, size_t size, unsigned *len, unsigned *gen)
{
    url[0] = 0;
    for (int i = from; i < n_sent; i++) {
        const char *t = sent[i % 64];
        if (!strncmp(t, "RP W= ", 6))
            snprintf(url, size, "%s", t + 6);
        else if (!strncmp(t, "RP W+ ", 6))
            snprintf(url + strlen(url), size - strlen(url), "%s", t + 6);
        else if (sscanf(t, "RP WPLAY %u %u", len, gen) == 2)
            return i;
    }
    return -1;
}

/* Écoute d'un direct : mise en route, pause, retour en arrière, retour au direct, longue pause */
static void test_live(void)
{
    char url[WEBRADIO_URL_MAX];
    unsigned len = 0, gen = 0;
    printf("radio en ligne en %s, %u octets/s\n", media_aac ? "AAC" : "MP3", (unsigned)media_rate);
    replay_link_up(false);
    replay_link_up(true);
    CHECK(!webradio_supported());               /* tant que le module ne s'est pas présenté */
    replay_link_event("HELLO bt_modem 0.11.0 cablage A");
    CHECK(webradio_supported());
    GET();
    uint32_t under0 = k.underruns, bad0 = k.bad_frames, f0 = s.fail_seq, e0 = s.end_seq;
    int n0 = n_sent;
    live_from = 300007;                         /* le direct est pris en route, en pleine trame */
    lv.reconnects = 0;
    webradio_play(&inter);
    int at = sent_url(n0, url, sizeof url, &len, &gen);
    CHECK(at == n_sent - 1 && !strcmp(url, inter.url) && len == strlen(inter.url) && n_sent - n0 >= 4);
    CHECK(!strcmp(wurl_asked, inter.url));
    GET();
    CHECK(s.state == REPLAY_STARTING && s.live && !strcmp(s.item.show, "France Inter") && s.dur_s == 0 && s.delay_s == 0);
    run(2500);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.live && !strcmp(s.web.url, inter.url) && s.web.kbps == 128 && k.aac == media_aac);
    silence_ms = 0;
    uint32_t w0 = written, t0 = test_ticks;
    double en0 = energy;
    run(30000);
    GET();
    CHECK(silence_ms == 0 && k.underruns == under0 && k.bad_frames <= bad0 + 2);
    CHECK(abs((int)(written - w0) - (int)(test_ticks - t0) * 48) < 3000);
    CHECK(sqrt((energy - en0) / (written - w0)) > 1000);
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0 && s.pos_s == 0 && s.dur_s == 0);
    CHECK(s.ahead_s >= 2 && s.ahead_s <= 6 && s.back_s >= 25 && lv.reconnects == 0);
    printf("   en direct : avance %u s, %u s à reculer, trames sautées %u\n", s.ahead_s, s.back_s, k.bad_frames - bad0);

    /* pause avant d'avoir rien entendu, pendant la connexion : à la reprise on est en direct, sans
     * retard affiché, et « DIRECT » ne coupe rien */
    replay_stop();
    run(300);
    webradio_play(&inter);
    run(200);
    GET();
    CHECK(s.state == REPLAY_STARTING);
    replay_pause(true);
    run(300);
    replay_pause(false);
    run(4000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0);
    silence_ms = 0;
    webradio_shift(INT32_MAX);
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0 && silence_ms == 0);
    run(3000);

    /* un direct n'a pas de position : replay_seek ne fait rien */
    int cmds = n_sent;
    replay_seek(5);
    run(300);
    GET();
    CHECK(s.state == REPLAY_PLAYING && n_sent == cmds && s.delay_s == 0);

    /* pause de dix secondes : on est dix secondes en retard, et on le reste */
    replay_pause(true);
    run(10000);
    GET();
    CHECK(s.state == REPLAY_PAUSED && s.delay_s >= 9 && s.delay_s <= 11);
    replay_pause(false);
    silence_ms = 0;
    run(5000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s >= 9 && s.delay_s <= 11 && silence_ms < 200);
    /* reculer, avancer, revenir au direct : dans ce qui a été reçu, sans rien redemander */
    webradio_shift(-10);
    run(800);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s >= 19 && s.delay_s <= 21);
    webradio_shift(10);
    run(800);
    GET();
    CHECK(s.delay_s >= 9 && s.delay_s <= 11);
    webradio_shift(INT32_MAX);
    run(2500);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0 && s.ahead_s >= 2 && s.ahead_s <= 6);
    webradio_shift(10);                         /* rien devant le direct */
    run(800);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0 && s.ahead_s >= 2);
    uint32_t could = s.back_s;
    CHECK(could >= 20);
    webradio_shift(-10000);                     /* plus loin que ce qui est gardé : au plus ancien */
    run(800);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s + 3 >= could && s.delay_s <= could + 3 && s.back_s <= 2);
    webradio_shift(INT32_MAX);
    run(2500);
    GET();
    CHECK(s.delay_s == 0 && n_sent == cmds && lv.reconnects == 0 && k.underruns == under0);

    /* longue pause : la radio garde un mégaoctet (65 s à 128 kbit/s, 43 s à 192), puis le serveur
     * raccroche. À la reprise on entend ce qui a été gardé, puis le flux rouvert, qui a repris plus
     * loin ; on reste en retard jusqu'à « DIRECT ». */
    uint32_t bad1 = k.bad_frames, kept = 1024u * 1024u / media_rate;
    replay_pause(true);
    run(150000);
    GET();
    CHECK(s.state == REPLAY_PAUSED && s.delay_s + 12 >= kept && s.delay_s <= kept + 8 && lv.reconnects > 0);
    replay_pause(false);
    silence_ms = 0;
    w0 = written, t0 = test_ticks;
    run(100000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s + 12 >= kept && s.delay_s <= kept + 8 && s.fail_seq == f0);
    CHECK(silence_ms < 300 && abs((int)(written - w0) - (int)(test_ticks - t0) * 48) < 20000);
    CHECK(k.bad_frames - bad1 <= 6);            /* la jonction des deux flux, rien de plus */
    printf("   après une longue pause : retard %u s, trames sautées %u, attentes %u\n", s.delay_s, k.bad_frames - bad1,
           k.underruns - under0);
    webradio_shift(INT32_MAX);
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.delay_s == 0);

    /* le titre en cours, donné par morceaux ; un morceau perdu, un autre flux : l'ancien reste */
    char m[48];
    snprintf(m, sizeof m, "RP T= %u Miles Davis - So", st.gen);
    CHECK(replay_link_event(m));
    snprintf(m, sizeof m, "RP T+ %u  What (remasterisé)", st.gen);
    CHECK(replay_link_event(m));
    GET();
    CHECK(!s.now[0]);
    snprintf(m, sizeof m, "RP T. %u 36", st.gen);
    CHECK(replay_link_event(m));
    GET();
    CHECK(!strcmp(s.now, "Miles Davis - So What (remasterisé)"));
    snprintf(m, sizeof m, "RP T= %u Nina Simone", st.gen);
    replay_link_event(m);
    snprintf(m, sizeof m, "RP T. %u 22", st.gen);            /* la suite, « - Sinnerman », s'est perdue */
    replay_link_event(m);
    snprintf(m, sizeof m, "RP T= %u Autre flux", st.gen + 1);
    replay_link_event(m);
    snprintf(m, sizeof m, "RP T. %u 10", st.gen + 1);
    replay_link_event(m);
    GET();
    CHECK(!strcmp(s.now, "Miles Davis - So What (remasterisé)"));
    snprintf(m, sizeof m, "RP T= %u", st.gen);               /* plus de titre */
    replay_link_event(m);
    snprintf(m, sizeof m, "RP T. %u 0", st.gen);
    replay_link_event(m);
    GET();
    CHECK(!s.now[0] && s.state == REPLAY_PLAYING);

    /* le module redémarre en pleine écoute : la station lui est redemandée, d'elle-même */
    int asks = web_asks;
    cmds = n_sent;
    restart("0.11.0");
    CHECK(web_asks == asks + 1 && sent_url(cmds, url, sizeof url, &len, &gen) >= 0 && !strcmp(url, inter.url));
    run(4000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.live && s.fail_seq == f0);

    /* revenir au DAB+ : le module est prévenu, rien n'est « terminé » */
    replay_stop();
    GET();
    CHECK(s.state == REPLAY_OFF && !replay_active() && !st.on && s.end_seq == e0 && s.fail_seq == f0);
    run(500);

    /* un morceau de l'adresse se perd : le module refuse, la radio la redonne d'elle-même */
    asks = web_asks;
    wurl_drop = 1;
    webradio_play(&inter);
    run(3000);
    GET();
    CHECK(web_asks == asks + 2 && s.state == REPLAY_PLAYING && s.fail_seq == f0 && !strcmp(wurl_asked, inter.url));
    /* elle se perd à chaque fois : trois demandes, puis on renonce */
    asks = web_asks;
    wurl_drop = 99;
    webradio_play(&inter);
    run(3000);
    GET();
    CHECK(web_asks == asks + 3 && s.state == REPLAY_OFF && s.fail_seq == f0 + 1 && strstr(s.error, "module"));
    wurl_drop = 0;

    /* ce que le module répond d'une station illisible ou muette : dit avec les mots d'une radio */
    web_err = "FORMAT";
    webradio_play(&inter);
    run(500);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f0 + 2 && strstr(s.error, "format"));
    web_err = "FILE";
    webradio_play(&inter);
    run(500);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f0 + 3 && !strcmp(s.error, "Cette radio ne répond pas"));
    web_err = "NOWIFI";
    webradio_play(&inter);
    run(500);
    GET();
    CHECK(s.fail_seq == f0 + 4 && strstr(s.error, "Wi-Fi"));
    web_err = NULL;

    /* le module ne dit pas le débit, ou son annonce se perd : la radio mesure, et reconnaît le genre */
    web_rate_hidden = true;
    webradio_play(&inter);
    run(4000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && k.aac == media_aac && k.rate > media_rate * 3 / 4 && k.rate < media_rate * 5 / 4);
    web_rate_hidden = false;
    replay_stop();
    run(300);
    info_lost = true;
    live_from = 500123;
    silence_ms = 0;
    webradio_play(&inter);
    run(6000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && k.aac == media_aac && silence_ms < 2600);
    info_lost = false;

    /* le Wi-Fi disparaît pour de bon : une minute de silence, puis l'abandon */
    net_down_ = true;
    run(15000);
    GET();
    CHECK(s.state == REPLAY_STARTING && s.live);
    run(60000);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f0 + 5 && !strcmp(s.error, "Réseau Wi-Fi injoignable"));
    net_down_ = false;

    /* une émission en replay prend la place d'une radio en ligne, et inversement */
    webradio_play(&inter);
    run(3000);
    replay_item_t it = {.id = 3, .start = 1, .dur_s = 100, .title = "essai"};
    replay_play(&it, "FRANCE INTER");
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && !s.live && s.dur_s > 0 && !lv.on);
    webradio_play(&inter);
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && s.live && s.dur_s == 0 && lv.on);
    replay_stop();
    run(300);

    /* module absent, puis module d'avant la 0.11.0 : dit tout de suite, rien n'est envoyé dans le vide */
    modem_absent = true;
    webradio_play(&inter);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f0 + 6 && strstr(s.error, "module"));
    modem_absent = false;
    modem_old = true;
    replay_link_event("HELLO bt_modem 0.10.0 cablage A");
    CHECK(!webradio_supported());
    cmds = n_sent;
    webradio_play(&inter);
    GET();
    CHECK(s.state == REPLAY_OFF && s.fail_seq == f0 + 7 && strstr(s.error, "mettre à jour") && sent_url(cmds, url, sizeof url, &len, &gen) < 0);
    modem_old = false;
    replay_link_event("HELLO bt_modem 0.11.0 cablage A");
    replay_audio_release();
}

/* Un flux écouté comme une radio en ligne, du début du fichier : il doit s'entendre sans trou, à la
 * bonne vitesse (ce qui dit que sa fréquence est bien convertie), tout le temps que dure le fichier */
static void test_direct(const char *path, char kind, uint32_t duration)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("fichier absent : %s\n", path);
        fails++;
        return;
    }
    free(mp3);
    free(aac_at);
    aac_at = NULL;
    fseek(f, 0, SEEK_END);
    mp3_len = (uint32_t)ftell(f);
    rewind(f);
    mp3 = malloc(mp3_len);
    mp3_len = (uint32_t)fread(mp3, 1, mp3_len, f);
    fclose(f);
    media_aac = kind == 'A';
    /* le débit vrai du fichier : c'est à ce rythme qu'un serveur le donnerait */
    media_rate = mp3_len / (duration ? duration : 1);
    uint32_t secs = duration;
    replay_stop();
    run(500);
    replay_link_event("HELLO bt_modem 0.11.0 cablage A");
    GET();
    uint32_t under0 = k.underruns, bad0 = k.bad_frames, f0 = s.fail_seq;
    live_from = 0;
    webradio_t w = {.name = "Essai", .url = "https://flux.example/essai", .codec = kind};
    webradio_play(&w);
    run(3000);
    GET();
    CHECK(s.state == REPLAY_PLAYING && k.aac == media_aac);
    silence_ms = 0;
    uint32_t w0 = written, t0 = test_ticks, listen = (secs > 46 ? 40 : secs > 12 ? secs - 6 : 4) * 1000;
    double en0 = energy;
    run(listen);
    GET();
    double rms = sqrt((energy - en0) / (written - w0 ? written - w0 : 1));
    printf("%s : %s, %u s écoutées, niveau %.0f, trames sautées %u, attentes %u, avance %u s\n", path, k.aac ? "AAC" : "MP3",
           listen / 1000, rms, k.bad_frames - bad0, k.underruns - under0, s.ahead_s);
    CHECK(s.state == REPLAY_PLAYING && s.fail_seq == f0 && silence_ms == 0 && k.underruns == under0);
    CHECK(k.bad_frames - bad0 <= 3);
    CHECK(abs((int)(written - w0) - (int)(test_ticks - t0) * 48) < 4000);
    CHECK(rms > 100);
    CHECK(s.delay_s == 0 && s.ahead_s >= 1 && s.ahead_s <= 8);
    replay_stop();
    run(500);
    replay_audio_release();
}

/* Un flux que le module a laissé passer mais que le poste ne sait pas décoder (du MPEG couche II
 * annoncé comme du MP3) : il n'est jamais dit « en écoute », et le lecteur renonce en le disant,
 * au lieu d'afficher « Connexion… » sans fin ou de faire attendre un réveil. */
static void test_mute(const char *path, uint32_t duration)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("fichier absent : %s\n", path);
        fails++;
        return;
    }
    free(mp3);
    free(aac_at);
    aac_at = NULL;
    fseek(f, 0, SEEK_END);
    mp3_len = (uint32_t)ftell(f);
    rewind(f);
    mp3 = malloc(mp3_len);
    mp3_len = (uint32_t)fread(mp3, 1, mp3_len, f);
    fclose(f);
    media_aac = false;
    media_rate = mp3_len / (duration ? duration : 1);
    replay_stop();
    run(500);
    replay_link_event("HELLO bt_modem 0.11.0 cablage A");
    GET();
    uint32_t f0 = s.fail_seq, w0 = written;
    live_from = 0;
    webradio_t w = {.name = "Essai", .url = "https://flux.example/couche2", .codec = 'M'};
    webradio_play(&w);
    bool playing = false;
    uint32_t t0 = test_ticks, gave_up = 0;
    for (int i = 0; i < 40000 && !gave_up; i++) {
        run(1);
        GET();
        playing = playing || s.state == REPLAY_PLAYING;
        if (s.state == REPLAY_OFF)
            gave_up = test_ticks - t0;
    }
    printf("%s : flux muet, abandon après %u ms\n", path, gave_up);
    CHECK(!playing && written == w0);
    CHECK(gave_up > 2000 && gave_up < 20000 && s.fail_seq == f0 + 1 && strstr(s.error, "format") && !st.on);
    run(500);
    replay_audio_release();
}

/* L'annuaire, vu de la radio : recherche par nom, plus écoutées, échecs, et le partage du canal des
 * listes avec le catalogue du replay */
static void test_web_lists(void)
{
    webradio_list_t l;
    webradio_t a;
    replay_list_t rl;
    replay_link_event("HELLO bt_modem 0.11.0 cablage A");
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_EMPTY && l.count == 0 && !webradio_item(0, &a));
    n_sent = 0;
    webradio_open_find("FIP");
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_LOADING && !l.top && !strcmp(l.query, "FIP") && l.count == 0);
    /* (précédés de « RP CAP 1 », dit une fois à un module qui vient de se présenter) */
    CHECK(n_sent >= 2 && !strcmp(sent[n_sent - 2], "RP FQ FIP") && !strncmp(sent[n_sent - 1], "RP WFIND ", 9));
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 20 && l.hidden == 0 && !l.truncated);
    CHECK(webradio_item(0, &a) && !strcmp(a.name, "FIP Essai 0") && a.codec == 'M' && a.kbps == 64 && !strcmp(a.country, "BE") &&
          !strcmp(a.url, "https://flux.example/station-0"));
    CHECK(webradio_item(19, &a) && !strcmp(a.name, "FIP Essai 76") && !webradio_item(20, &a) && !webradio_item(-1, &a));
    /* la même recherche ressert sans rien redemander ; une autre remplace la liste */
    n_sent = 0;
    uint32_t number = l.list;
    webradio_open_find("FIP");
    webradio_list(&l);
    CHECK(n_sent == 0 && l.state == WEBRADIO_LIST_READY && l.count == 20 && l.list == number);
    webradio_open_find("Essai");
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_LOADING && l.count == 0 && l.list != number);
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 60 && l.hidden == 8 && l.truncated);
    CHECK(webradio_item(1, &a) && a.codec == 'A' && !strcmp(a.country, "FR"));
    /* les plus écoutées */
    n_sent = 0;
    webradio_open_top();
    run(4000);
    webradio_list(&l);
    CHECK(l.top && l.state == WEBRADIO_LIST_READY && l.count == 60 && l.truncated && n_sent == 1 && !strncmp(sent[0], "RP WTOP FR ", 11));
    /* rien de ce nom */
    webradio_open_find("zzz");
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 0 && l.hidden == 0 && !l.truncated);
    /* une ligne dont l'adresse ne tient pas est jetée entière, la suivante est lue */
    webradio_open_find("longue");
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 1 && webradio_item(0, &a) && !strcmp(a.name, "Juste après"));
    /* l'annuaire ne répond pas, puis répond */
    api_fail = "DIR";
    webradio_open_find("FIP");
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_FAILED && l.count == 0 && l.error && strstr(l.error, "annuaire"));
    api_fail = "NOWIFI";
    webradio_retry();
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_FAILED && strstr(l.error, "Wi-Fi"));
    api_fail = NULL;
    webradio_retry();
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 20);
    /* module muet : l'attente a une fin */
    modem_absent = true;
    webradio_open_find("Radio");
    run(6000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_FAILED && strstr(l.error, "module"));
    modem_absent = false;
    webradio_retry();
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 52 && l.hidden == 8 && !l.truncated);
    /* le canal des listes est partagé : une journée du replay demandée pendant que l'annuaire répond
     * lui prend le canal ; l'annuaire le dit, et se redemande quand on y revient */
    api_ms = 3000;
    webradio_open_top();
    run(500);
    replay_open_day(0xF201, "FRANCE INTER", 0);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_FAILED);
    run(40000);
    replay_list(&rl);
    CHECK(rl.state == REPLAY_LIST_READY && rl.count > 0);
    webradio_open_top();
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 60);
    /* et l'inverse : l'annuaire demandé pendant qu'une journée se charge ; elle reprend ensuite */
    replay_open_day(0xF201, "FRANCE INTER", 2);
    run(4000);
    replay_list(&rl);
    CHECK(rl.state == REPLAY_LIST_LOADING);
    uint16_t part = rl.count;
    webradio_open_find("FIP");
    run(4000);
    webradio_list(&l);
    replay_list(&rl);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 20 && rl.state == REPLAY_LIST_EMPTY && rl.count == part);
    replay_open_day(0xF201, "FRANCE INTER", 2);
    run(40000);
    replay_list(&rl);
    CHECK(rl.state == REPLAY_LIST_READY && rl.count >= part);
    /* le module redémarre pendant une demande à l'annuaire */
    webradio_open_find("Radio Essai 1");
    run(500);
    CHECK(!replay_link_event("HELLO bt_modem 0.11.0 cablage A"));
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_FAILED);
    webradio_retry();
    run(4000);
    webradio_list(&l);
    CHECK(l.state == WEBRADIO_LIST_READY && l.count == 8 && l.hidden == 1);
}

/* Les favorites, leur numéro qui ne change pas, et la dernière station écoutée */
static void test_web_favs(void)
{
    webradio_t a = inter, b = {.name = "FIP Jazz", .url = "https://icecast.radiofrance.fr/fipjazz-hifi.aac", .country = "FR", .codec = 'A', .kbps = 192}, g;
    uint16_t ua, ub, u;
    CHECK(webradio_fav_count() == 0 && !webradio_fav_get(0, &g, &u) && !webradio_fav_uid(a.url) && !webradio_fav_uid(""));
    CHECK(!webradio_fav_find(0, &g) && !webradio_fav_find(1, &g));
    store_writes = 0;
    CHECK(webradio_fav_add(&a) && webradio_fav_add(&b) && webradio_fav_count() == 2 && store_writes == 2);
    ua = webradio_fav_uid(a.url), ub = webradio_fav_uid(b.url);
    CHECK(ua && ub && ua != ub);
    CHECK(stored_len[STORE_WEBFAVS] == 16 + 4 + 2 * (4 + sizeof a));       /* deux stations écrites, pas la table entière */
    CHECK(webradio_fav_get(1, &g, &u) && u == ub && !strcmp(g.name, "FIP Jazz") && g.codec == 'A' && g.kbps == 192 && !strcmp(g.country, "FR"));
    CHECK(webradio_fav_find(ua, &g) && !strcmp(g.url, a.url));
    /* la même adresse sous un autre nom : mise à jour, même numéro */
    snprintf(a.name, sizeof a.name, "Inter");
    CHECK(webradio_fav_add(&a) && webradio_fav_count() == 2 && webradio_fav_uid(a.url) == ua && webradio_fav_find(ua, &g) && !strcmp(g.name, "Inter"));
    /* refusées : sans nom, sans adresse */
    g = a;
    g.name[0] = 0;
    CHECK(!webradio_fav_add(&g));
    g = a;
    g.url[0] = 0;
    CHECK(!webradio_fav_add(&g) && webradio_fav_count() == 2);
    /* en retirer une ne change pas le numéro de l'autre ; remise, elle en reçoit un nouveau */
    webradio_fav_remove(a.url);
    CHECK(webradio_fav_count() == 1 && !webradio_fav_uid(a.url) && webradio_fav_uid(b.url) == ub && !webradio_fav_find(ua, &g));
    CHECK(webradio_fav_get(0, &g, &u) && u == ub);
    CHECK(webradio_fav_add(&a) && webradio_fav_uid(a.url) && webradio_fav_uid(a.url) != ua && webradio_fav_uid(a.url) != ub);
    webradio_fav_remove("https://pas.dans.la/liste");
    CHECK(webradio_fav_count() == 2);
    /* la liste pleine */
    for (int i = 0; webradio_fav_count() < WEBRADIO_FAVS_MAX; i++) {
        g = b;
        snprintf(g.url, sizeof g.url, "https://flux.example/station-%d", i);
        CHECK(webradio_fav_add(&g));
    }
    g = b;
    snprintf(g.url, sizeof g.url, "https://flux.example/de-trop");
    CHECK(!webradio_fav_add(&g) && webradio_fav_count() == WEBRADIO_FAVS_MAX);
    CHECK(stored_len[STORE_WEBFAVS] == 16 + 4 + WEBRADIO_FAVS_MAX * (4 + sizeof a) && stored_len[STORE_WEBFAVS] < sizeof stored[0]);
    /* tous les numéros sont différents */
    for (int i = 0; i < WEBRADIO_FAVS_MAX; i++)
        for (int j = i + 1; j < WEBRADIO_FAVS_MAX; j++) {
            uint16_t x, y;
            webradio_fav_get(i, &g, &x);
            webradio_fav_get(j, &g, &y);
            CHECK(x && x != y);
        }
    while (webradio_fav_count() > 1) {
        webradio_fav_get(1, &g, &u);
        webradio_fav_remove(g.url);
    }
    /* dernière station écoutée : écrite quand elle change, pas quand on réécoute la même */
    store_writes = 0;
    CHECK(!webradio_last(&g));
    webradio_set_last(&b);
    CHECK(webradio_last(&g) && !strcmp(g.url, b.url) && !strcmp(g.name, "FIP Jazz") && store_writes == 1);
    webradio_set_last(&b);
    CHECK(store_writes == 1);
    webradio_set_last(&inter);
    CHECK(webradio_last(&g) && !strcmp(g.url, inter.url) && store_writes == 2);
    webradio_set_last(NULL);
    CHECK(!webradio_last(&g) && store_writes == 3);
    webradio_set_last(NULL);
    CHECK(store_writes == 3);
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
    test_blip();
    test_find();
    test_favs();
    test_web_lists();
    test_web_favs();
    test_live();
    /* Les mêmes gestes sur une émission en AAC, puis ce qui lui est propre ; à 48 kHz comme celles
     * de Radio France, puis à 44,1 kHz. Et la même chose en radio en ligne. */
    int i = 2;
    for (; i < argc && strcmp(argv[i], "--direct"); i++) {
        run(3000);
        free(mp3);
        free(aac_at);
        use_aac(argv[i]);
        test_play();
        test_live();
        test_aac();             /* en dernier : il abîme le flux pour voir ce qu'en fait le décodeur */
    }
    /* Des flux écoutés en direct : fréquences des radios à bas débit, HE-AAC, vrais flux captés */
    for (; i < argc; ) {
        if (i + 3 < argc && !strcmp(argv[i], "--direct")) {
            test_direct(argv[i + 1], argv[i + 2][0], (uint32_t)atoi(argv[i + 3]));
            i += 4;
        } else if (i + 2 < argc && !strcmp(argv[i], "--muet")) {
            test_mute(argv[i + 1], (uint32_t)atoi(argv[i + 2]));
            i += 3;
        } else {
            printf("argument inattendu : %s\n", argv[i]);
            return 2;
        }
    }
    printf(fails ? "%d échecs\n" : "replay : tout passe\n", fails);
    return fails != 0;
}
