#include "rpplayer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "log.h"
#include "maj_version.h"
#include "neaacdec.h"
#include "radio.h"
#include "replay.h"
#include "resample.h"
#include "rpcat.h"
#include "rpchan.h"
#include "semphr.h"
#include "wrcat.h"
#include "task.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "minimp3.h"
#pragma GCC diagnostic pop

#ifndef RP_BIG
#define RP_BIG __attribute__((section(".sdram"), aligned(32)))
#endif

#define RING (4u * 1024u * 1024u)   /* 4 min 20 à 128 kbit/s */
#define AHEAD_MAX (1024u * 1024u)   /* 65 s d'avance : le Wi-Fi peut disparaître une minute */
#define REFILL (64u * 1024u)        /* on redemande par paquets de 4 s */
#define START_MS 1500u              /* avance avant de jouer */
#define RESTART_MS 4000u            /* après un manque de données */
#define STALL_MS 60000u             /* plus rien ne vient : abandon */
#define HOLD_MAX_MS 100000u         /* fin d'un épisode tenue pour le suivant : au-delà, le direct reprend ; plus que
                                     * l'attente d'une liste d'épisodes (80 s), dont l'échec arrive avant */
#define OUT_AHEAD 4800u             /* 100 ms dans la sortie audio */
#define LIN 4096                    /* ~10 trames sous les yeux du décodeur, pour se synchroniser */
#define DEFAULT_RATE 16000u         /* 128 kbit/s, en attendant de savoir */
#define URL_CHUNK 40                /* morceau d'adresse par message : « RP W= » et 40 caractères font 46 sur 47 */
#define LIVE_CAUGHT_MS 1500u        /* radio en ligne : sous ce retard, on est de nouveau en direct */
#define MUTE_S 8u                   /* tant de secondes de flux sans en tirer un son : le poste ne sait pas le lire */
#define MUTE_MIN (64u * 1024u)      /* … et au moins tant d'octets, pour les petits débits */
#ifndef RP_LIVE_START
#define RP_LIVE_START 0u            /* essais : compteur de départ d'un direct, pour le faire repasser par zéro */
#endif

static uint8_t ring[RING] RP_BIG;

/* Flux en cours. Positions en octets depuis son début, lui-même à `base_ms` dans l'émission. */
static struct {
    bool active, paused, eof, buffering, filling;
    bool playing;                   /* du son est déjà sorti : un manque est une coupure */
    bool aac, format_known;         /* flux AAC (trames ADTS) et non MP3 ; dit par le modem, ou vu au début du flux */
    uint32_t epoch;                 /* change à chaque saut : le décodage en cours est à jeter */
    uint32_t rd, wr;
    uint32_t base_ms, total_ms, rate;
    uint8_t gen;
    TickType_t last_data;
    replay_item_t item;
    char station[49];
    /* Radio en ligne (webradio.h) : un flux sans fin, que le module va chercher à l'adresse donnée */
    bool live;
    webradio_t web;
    uint32_t kept;                  /* octets reçus encore dans le tampon derrière `wr`, plafonnés à ce qu'il garde */
    uint32_t mute;                  /* octets passés depuis le dernier son sorti */
    bool shifted;                   /* l'auditeur a mis en pause ou reculé : il est en retard sur le direct */
    uint32_t lead_ms;               /* avance habituelle de ce flux, relevée tant qu'on l'écoute en direct */
    uint8_t retries;                /* demandes refaites parce que l'adresse était mal arrivée */
    char now[WEBRADIO_TITLE_MAX];   /* titre en cours */
    /* Enchaînement des épisodes (replay_hold_end) : au bout de l'émission, le lecteur garde la main, en
     * silence, jusqu'à ce que l'interface lance la suivante ou arrête. Le DAB+ ne reprend pas entre les deux. */
    bool hold_end;
    bool ended;                     /* fin atteinte et tenue */
    TickType_t ended_at;
} pl;
static char title_in[WEBRADIO_TITLE_MAX];   /* titre en cours de réception, par morceaux */
static uint32_t end_seq, fail_seq, received, underruns, bad_frames;
static const char *fail_text = "";
static bool link_ok;
/* Le module sait chercher les émissions que Radio France ne publie qu'en AAC (version 0.9.0 ou plus) :
 * on lui dit, une fois après chacune de ses présentations, que cette radio sait les lire. Sans ce mot,
 * il ne les propose pas : une radio plus ancienne ne reçoit que du MP3. */
static bool module_aac, caps_sent;
/* Le module s'est présenté depuis que la liaison est là, et sait écouter une radio en ligne (0.11.0 ou plus) */
static bool module_known, module_web;
/* Le module a-t-il redémarré depuis sa dernière présentation ? Il garde en mémoire vive l'adresse des
 * émissions qu'il a listées : redémarré, il les a oubliées, et nos listes ne valent plus rien. Mais il
 * se présente aussi (« HELLO ») chaque fois que la liaison revient après avoir sauté, et elle saute
 * 0,2 s à chaque démarrage de son Wi-Fi, donc à la première demande de replay : il n'a alors rien
 * oublié. Ce qui distingue les deux : « PROBE », qu'il n'envoie qu'une fois, quand il établit la
 * liaison après son démarrage (esp32/main/link.c), ou une version qui a changé. Vrai au départ : la
 * première présentation est celle d'un module dont on ne sait rien. */
static bool module_restarted = true;
static char module_version[MAJ_VERSION_MAX];
/* Le canal des listes sert tantôt au catalogue du replay, tantôt à l'annuaire des radios en ligne :
 * celui qui le prend fait abandonner à l'autre la liste qu'il recevait */
static bool list_web;

static SemaphoreHandle_t mutex;

void rp_lock(void)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
}

void rp_unlock(void)
{
    xSemaphoreGive(mutex);
}

bool rp_send(const char *cmd)
{
    if (!link_ok)
        return false;
    if (module_aac && !caps_sent)
        caps_sent = btlink_send("RP CAP 1");
    return btlink_send(cmd);
}

uint8_t rp_list_open(void)
{
    if (list_web)
        wrcat_lost();
    list_web = false;
    return rpchan_open(BL_CH_LIST);
}

uint8_t wr_list_open(void)
{
    if (!list_web)
        rpcat_yield();
    list_web = true;
    return rpchan_open(BL_CH_LIST);
}

void rp_list_close(void)
{
    rpchan_close(BL_CH_LIST);
}

/* ---------------------------------------------------------------- canaux de données */

static uint32_t rate_now(void)
{
    return pl.rate ? pl.rate : DEFAULT_RATE;
}

static bool ch_want(int ch)
{
    if (ch == BL_CH_LIST)
        return true;
    uint32_t ahead = pl.wr - pl.rd;
    if (ahead >= AHEAD_MAX)
        pl.filling = false;
    else if (ahead + REFILL <= AHEAD_MAX)
        pl.filling = true;
    return pl.filling;
}

static uint32_t ch_room(int ch)
{
    /* listes : traitées au vol. Audio : le tampon est bien plus grand que l'avance maximale, la
     * place ne manque pas ; le reste sert de mémoire pour reculer. */
    return ch == BL_CH_LIST ? 65536u : RING - (pl.wr - pl.rd);
}

static void ch_data(int ch, const uint8_t *p, uint32_t n)
{
    if (ch == BL_CH_LIST) {
        if (list_web)
            wrcat_data(p, n);
        else
            rpcat_data(p, n);
        return;
    }
    uint32_t pos = pl.wr % RING, first = RING - pos;
    if (first > n)
        first = n;
    memcpy(ring + pos, p, first);
    memcpy(ring, p + first, n - first);
    pl.wr += n;
    /* un direct écouté des jours fait repasser `wr` par zéro : ce qui reste derrière lui se compte à part */
    pl.kept = pl.kept + n < RING - AHEAD_MAX ? pl.kept + n : RING - AHEAD_MAX;
    received += n;
    pl.last_data = xTaskGetTickCount();
}

static void ch_end(int ch)
{
    if (ch != BL_CH_LIST)
        pl.eof = true;
    else if (list_web)
        wrcat_end();
    else
        rpcat_end();
}

static const rpchan_ops_t ops = {ch_want, ch_room, ch_data, ch_end};

void replay_init(void)
{
    mutex = xSemaphoreCreateMutex();
    rpchan_init(&ops);
}

bool replay_link_grant(uint32_t *grant)
{
    rp_lock();
    bool ok = rpchan_grant(grant);
    rp_unlock();
    return ok;
}

bool replay_link_receive(const uint8_t *pcm)
{
    rp_lock();
    bool ok = rpchan_receive(pcm);
    rp_unlock();
    return ok;
}

/* ---------------------------------------------------------------- commandes (verrou pris) */

static void halt(void)
{
    pl.hold_end = pl.ended = false;
    if (!pl.active)
        return;
    pl.active = false;
    pl.epoch++;
    rpchan_close(BL_CH_AUDIO);
    rp_send("RP STOP");
}

static void failed(const char *why)
{
    halt();
    fail_text = why;
    fail_seq++;
    LOG("replay", "arrêt : %s", why);
}

/* Demande l'émission à partir de la seconde `sec` */
static void request(uint32_t sec)
{
    char cmd[BL_MSG_MAX];
    pl.gen = rpchan_open(BL_CH_AUDIO);
    pl.rd = pl.wr = pl.live ? RP_LIVE_START : 0;
    pl.base_ms = sec * 1000u;
    pl.eof = false;
    pl.ended = false;
    pl.filling = pl.buffering = true;
    pl.playing = false;
    pl.aac = pl.format_known = false;
    pl.epoch++;
    pl.last_data = xTaskGetTickCount();
    pl.shifted = false;
    pl.lead_ms = 0;
    pl.kept = pl.mute = 0;
    title_in[0] = 0;
    bool sent = true;
    if (pl.live) {
        /* L'adresse du flux d'abord, par morceaux : elle ne tient pas dans un message. Sa longueur
         * suit, le module refuse une adresse dont il manquerait un morceau. */
        size_t len = strlen(pl.web.url);
        for (size_t at = 0; at < len && sent; at += URL_CHUNK) {
            snprintf(cmd, sizeof cmd, "RP W%c %.*s", at ? '+' : '=', URL_CHUNK, pl.web.url + at);
            sent = rp_send(cmd);
        }
        snprintf(cmd, sizeof cmd, "RP WPLAY %u %u", (unsigned)len, pl.gen);
    } else {
        snprintf(cmd, sizeof cmd, "RP PLAY %lu %lu %u", (unsigned long)pl.item.id, (unsigned long)sec, pl.gen);
    }
    if (!sent || !rp_send(cmd))
        failed(replay_error_text("MODEM"));
}

/* Position du prochain octet à décoder, en ms dans l'émission */
static uint32_t read_ms(void)
{
    return pl.base_ms + (uint32_t)((uint64_t)pl.rd * 1000u / rate_now());
}

/* Position entendue : la sortie audio a encore un peu de son devant elle */
static uint32_t heard_ms(void)
{
    uint32_t ms = read_ms(), out = pl.playing ? audio_out_level() / 48u : 0;
    return ms > pl.base_ms + out ? ms - out : pl.base_ms;
}

/* ---------------------------------------------------------------- interface */

void replay_play(const replay_item_t *it, const char *station)
{
    rp_lock();
    pl.active = true;
    pl.paused = false;
    pl.live = false;
    pl.hold_end = false;    /* l'interface la redemande pour chaque épisode qu'elle enchaîne */
    pl.item = *it;
    snprintf(pl.station, sizeof pl.station, "%s", station);
    pl.rate = 0;
    pl.total_ms = it->dur_s * 1000u;
    request(0);
    rp_unlock();
}

/* ---------------------------------------------------------------- radios en ligne */

bool webradio_supported(void)
{
    return link_ok && module_web;
}

void webradio_play(const webradio_t *st)
{
    rp_lock();
    /* Ce qui jouait cède la place : la demande qui suit le remplace dans le module, sans « RP STOP »
     * (la file d'envoi n'a que huit places, et une longue adresse en prend six) */
    pl.paused = false;
    pl.live = true;
    pl.web = *st;
    pl.web.name[sizeof pl.web.name - 1] = pl.web.url[sizeof pl.web.url - 1] = pl.web.country[sizeof pl.web.country - 1] = 0;
    memset(&pl.item, 0, sizeof pl.item);
    snprintf(pl.item.show, sizeof pl.item.show, "%s", pl.web.name);
    pl.station[0] = 0;
    pl.rate = 0;
    pl.total_ms = 0;
    pl.retries = 0;
    pl.now[0] = 0;
    pl.hold_end = false;
    pl.active = true;
    if (link_ok && module_known && !module_web)
        failed(webradio_error_text("OLD"));     /* un module plus ancien ne connaît pas cette demande : il ne répondrait rien */
    else if (!pl.web.url[0])
        failed(webradio_error_text("GONE"));
    else
        request(0);
    rp_unlock();
}

/* Avance habituelle du flux, en octets : ce que le serveur donne d'emblée, et qu'on garde devant soi */
static uint32_t lead_bytes(void)
{
    return (uint32_t)((uint64_t)pl.lead_ms * rate_now() / 1000u);
}

/* Ce qu'on peut reculer : ce qui est encore dans le tampon derrière la lecture. Tout se compte en
 * écarts, jamais en positions : `rd` et `wr` repassent par zéro au bout de 4 Gio. */
static uint32_t back_bytes(void)
{
    uint32_t ahead = pl.wr - pl.rd;
    return pl.kept > ahead ? pl.kept - ahead : 0;
}

void webradio_shift(int32_t seconds)
{
    rp_lock();
    if (pl.active && pl.live) {
        uint32_t ahead = pl.wr - pl.rd, lead = lead_bytes(), floor = rate_now() / 1000u * START_MS;
        /* Le direct : ce qu'on avait devant soi avant de reculer reste devant, et jamais moins que
         * de quoi jouer sans attendre. */
        if (lead < floor)
            lead = floor;
        int64_t fwd = ahead > lead ? ahead - lead : 0, back = back_bytes();
        int64_t move = seconds == INT32_MAX ? fwd : (int64_t)seconds * rate_now();
        if (move > fwd)
            move = fwd;
        if (move < -back)
            move = -back;
        if (move) {
            if (move < 0)
                pl.shifted = true;
            pl.rd += (uint32_t)move;        /* modulo 2^32, comme `wr` */
            pl.epoch++;
            audio_out_flush();
        }
    }
    rp_unlock();
}

void replay_pause(bool pause)
{
    rp_lock();
    if (pl.active) {
        if (pl.ended && pl.paused && !pause)
            pl.ended_at = xTaskGetTickCount();  /* la tenue ne compte pas pendant une pause */
        pl.paused = pause;
        /* Le direct continue sans nous. Pas avant d'avoir rien entendu : l'avance habituelle du
         * flux n'est pas encore connue, et ce qui s'amasse pendant la pause en fera partie. */
        if (pause && pl.live && pl.playing && pl.lead_ms)
            pl.shifted = true;
    }
    pl.last_data = xTaskGetTickCount();
    rp_unlock();
}

void replay_seek(uint32_t sec)
{
    rp_lock();
    if (pl.active && !pl.live) {    /* un flux en direct n'a pas de position : webradio_shift() */
        uint32_t ms = sec * 1000u;
        if (pl.total_ms && ms + 2000u > pl.total_ms)
            ms = pl.total_ms > 2000u ? pl.total_ms - 2000u : 0;
        /* Déjà dans le tampon (ce qui vient d'être joué, ou l'avance) : on y va tout de suite */
        int64_t to = ((int64_t)ms - pl.base_ms) * rate_now() / 1000;
        pl.ended = false;           /* fin tenue : l'émission reprend là, sa fin reviendra */
        uint32_t oldest = pl.wr > RING - AHEAD_MAX ? pl.wr - (RING - AHEAD_MAX) : 0;
        if (pl.rate && to >= (int64_t)oldest && (to < (int64_t)pl.wr || (pl.eof && to <= (int64_t)pl.wr))) {
            pl.rd = (uint32_t)to;
            pl.epoch++;
        } else {
            request(ms / 1000u);
        }
        audio_out_flush();
    }
    rp_unlock();
}

void replay_hold_end(bool hold)
{
    rp_lock();
    if (pl.active && !pl.live)
        pl.hold_end = hold;
    rp_unlock();
}

void replay_stop(void)
{
    rp_lock();
    halt();
    rp_unlock();
}

void replay_off(void)
{
    rp_lock();
    halt();
    rp_send("RP OFF");
    rp_unlock();
}

bool replay_active(void)
{
    return pl.active;
}

void replay_get(replay_status_t *st)
{
    memset(st, 0, sizeof *st);
    rp_lock();
    st->end_seq = end_seq;
    st->fail_seq = fail_seq;
    st->error = fail_text;
    if (pl.active) {
        /* « en écoute » : du son est sorti. Des octets d'avance ne suffisent pas : un flux que le
         * poste ne sait pas décoder en donne aussi. */
        st->state = pl.paused ? REPLAY_PAUSED : pl.buffering || !pl.playing || pl.ended ? REPLAY_STARTING : REPLAY_PLAYING;
        st->ended = pl.ended;
        st->item = pl.item;
        memcpy(st->station, pl.station, sizeof st->station);
        st->dur_s = pl.total_ms / 1000u;
        st->pos_s = heard_ms() / 1000u;
        if (st->dur_s && st->pos_s > st->dur_s)
            st->pos_s = st->dur_s;
        st->ahead_s = (pl.wr - pl.rd) / rate_now();
        if (pl.live) {
            uint32_t ahead_ms = (uint32_t)((uint64_t)(pl.wr - pl.rd) * 1000u / rate_now());
            st->live = true;
            st->web = pl.web;
            memcpy(st->now, pl.now, sizeof st->now);
            st->pos_s = st->dur_s = 0;
            st->delay_s = pl.shifted && ahead_ms > pl.lead_ms ? (ahead_ms - pl.lead_ms) / 1000u : 0;
            st->back_s = back_bytes() / rate_now();
        }
    }
    rp_unlock();
}

void replay_stats(replay_stats_t *st)
{
    st->received = received;
    st->ahead = pl.wr - pl.rd;
    st->underruns = underruns;
    st->bad_frames = bad_frames;
    st->rate = pl.rate;
    st->aac = pl.aac;
}

/* ---------------------------------------------------------------- événements du modem */

/* Titre en cours d'une radio en ligne : « RP T= <flux> <début> », « RP T+ <flux> <suite> »…, puis
 * « RP T. <flux> <longueur> ». Un titre dont un morceau s'est perdu n'a pas la longueur annoncée : il
 * n'est pas affiché, l'ancien reste. */
static void title_event(const char *m)
{
    char *end;
    unsigned long gen = strtoul(m + 6, &end, 10);
    if (!pl.active || !pl.live || gen != pl.gen)
        return;
    if (m[4] == '.') {
        if (strlen(title_in) == strtoul(end, NULL, 10))
            memcpy(pl.now, title_in, sizeof pl.now);
        title_in[0] = 0;
        return;
    }
    if (m[4] == '=')
        title_in[0] = 0;
    if (*end == ' ')
        end++;
    size_t n = strlen(title_in);
    snprintf(title_in + n, sizeof title_in - n, "%s", end);
}

bool replay_link_event(const char *m)
{
    unsigned gen = 0;
    unsigned long bytes = 0, rate = 0;
    char code[16] = "", kind[4] = "";
    if (!strncmp(m, "PROBE", 5)) {
        /* le module vient de démarrer : sa présentation suit */
        rp_lock();
        module_restarted = true;
        rp_unlock();
        return false;                /* d'autres s'y intéressent aussi */
    }
    if (!strncmp(m, "HELLO", 5)) {
        /* Le modem vient de démarrer, ou la liaison de se rétablir.
         * « HELLO bt_modem 0.9.0 cablage A » : sa version dit ce qu'il sait faire. */
        char version[MAJ_VERSION_MAX] = "";
        sscanf(m, "HELLO %*s %11s", version);
        rp_lock();
        bool restarted = module_restarted || strcmp(version, module_version);
        module_restarted = false;
        snprintf(module_version, sizeof module_version, "%s", version);
        module_aac = maj_version(version) >= maj_version("0.9.0");
        module_web = maj_version(version) >= maj_version("0.11.0");
        module_known = true;
        caps_sent = false;
        if (restarted) {
            /* nos numéros ne valent plus rien */
            rpcat_invalidate();
        } else {
            /* la liaison n'a fait que sauter : les listes restent, la demande en cours est refaite */
            LOG("replay", "liaison revenue, module non redémarré : listes gardées");
            rpcat_resume();
        }
        wrcat_lost();
        /* une radio en ligne ne dépend d'aucun numéro du module : s'il a redémarré en pleine
         * écoute, on la lui redemande */
        if (restarted && pl.active && pl.live && module_web)
            request(0);
        rp_unlock();
        return false;                /* d'autres s'y intéressent aussi */
    }
    if (strncmp(m, "RP ", 3))
        return false;
    rp_lock();
    if (!strncmp(m, "RP T", 4) && (m[4] == '=' || m[4] == '+' || m[4] == '.') && m[5] == ' ') {
        title_event(m);
    } else if (sscanf(m, "RP INFO %u %lu %lu %3s", &gen, &bytes, &rate, kind) >= 3) {
        /* radio en ligne : le module dit le genre du flux même quand il n'en connaît pas le débit */
        if (pl.active && gen == pl.gen && (rate >= 1000 || pl.live)) {
            if (rate >= 1000) {
                pl.rate = rate;
                pl.total_ms = pl.live ? 0 : (uint32_t)((uint64_t)bytes * 1000u / rate);
            }
            pl.aac = kind[0] == 'A';
            pl.format_known = true;
        }
    } else if (sscanf(m, "RP ERR %u %15s", &gen, code) == 2) {
        if (pl.active && gen == pl.gen && pl.live) {
            /* un morceau de l'adresse s'est perdu en route : on la redonne, deux fois au plus */
            if (!strcmp(code, "GONE") && pl.retries < 2) {
                pl.retries++;
                request(0);
            } else {
                failed(webradio_error_text(code));
            }
        } else if (pl.active && gen == pl.gen) {
            if (!strcmp(code, "GONE"))
                rpcat_invalidate();
            failed(replay_error_text(code));
        }
    }
    rp_unlock();
    return true;
}

void replay_link_up(bool up)
{
    link_ok = up;
    module_known = module_web = false;
    /* Le module a peut-être redémarré (il est éteint pendant la veille) et tout oublié, ou repris une
     * version plus ancienne : on attend qu'il se présente de nouveau pour lui redire ce que cette
     * radio sait lire */
    module_aac = caps_sent = false;
    /* Liaison rétablie sans écoute en cours : si le modem jouait encore pour nous (radio redémarrée,
     * « RP STOP » perdu), il s'arrête et peut couper son Wi-Fi */
    if (up && !replay_active())
        rp_send("RP STOP");
}

void replay_link_poll(void)
{
    static TickType_t last;
    TickType_t now = xTaskGetTickCount();
    if (now - last < pdMS_TO_TICKS(500))
        return;
    last = now;
    rp_lock();
    rpcat_poll();
    wrcat_poll();
    /* L'avance est épuisée et plus rien n'arrive : le réseau est perdu pour de bon */
    if (pl.active && !pl.paused && pl.buffering && !pl.eof && now - pl.last_data > pdMS_TO_TICKS(STALL_MS))
        failed(replay_error_text("WIFI"));
    /* Fin tenue pour un épisode suivant que l'interface n'a pas lancé : le direct reprend */
    if (pl.active && pl.ended && !pl.paused && now - pl.ended_at > pdMS_TO_TICKS(HOLD_MAX_MS)) {
        LOG("replay", "pas d'épisode suivant lancé : retour au direct");
        halt();
    }
    rp_unlock();
}

/* ---------------------------------------------------------------- tâche audio */

static mp3dec_t dec;
static uint8_t lin[LIN];
static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
static int16_t conv[RS441_MAX_OUT(1152) * 2];
static rs441_t rs;

/* --- Fréquences des petites radios en ligne : 22,05 ou 24 kHz (MP3 à bas débit), 32 kHz. Le son est
 * ramené à 48 kHz par une courbe passant par quatre échantillons voisins (Catmull-Rom) : moins fin
 * que le filtre du 44,1 kHz (resample.h), bien assez pour ces flux-là. ------------------------------ */
#define ANY_PART 384u                   /* trames converties à la fois : 1152 en sortent à 16 kHz */
static struct {
    uint32_t hz;                        /* fréquence d'entrée, 0 = à initialiser */
    uint32_t step, frac;                /* pas et position entre y[1] et y[2], en 65536es de trame */
    float y[4][2];
} any;

static void any_init(uint32_t hz)
{
    memset(&any, 0, sizeof any);
    any.hz = hz;
    any.step = (uint32_t)(((uint64_t)hz << 16) / 48000u);
}

static uint32_t any_process(const int16_t *in, uint32_t n, int16_t *out)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        memmove(any.y[0], any.y[1], 3 * sizeof any.y[0]);
        any.y[3][0] = in[2 * i];
        any.y[3][1] = in[2 * i + 1];
        for (; any.frac < 65536u; any.frac += any.step) {
            float t = (float)any.frac * (1.0f / 65536.0f);
            for (int c = 0; c < 2; c++) {
                float a = any.y[0][c], b = any.y[1][c], d = any.y[2][c], e = any.y[3][c];
                float v = b + 0.5f * t * (d - a + t * (2.0f * a - 5.0f * b + 4.0f * d - e + t * (3.0f * (b - d) + e - a)));
                out[2 * o + c] = v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)v;
            }
            o++;
        }
        any.frac -= 65536u;
    }
    return o;
}

/* Verse du son décodé (stéréo) dans la sortie, qui tourne à 48 kHz. Retourne false si sa fréquence
 * n'est pas de celles que le poste sait convertir. */
static bool pcm_out(const int16_t *in, uint32_t frames, uint32_t hz)
{
    if (hz == 48000) {
        audio_out_write(in, frames);
    } else if (hz == 44100) {
        for (uint32_t done = 0; done < frames; done += 1152) {
            uint32_t part = frames - done > 1152 ? 1152 : frames - done;
            audio_out_write(conv, rs441_process(&rs, in + 2 * done, part, conv));
        }
    } else if (hz >= 16000 && hz < 48000) {
        if (any.hz != hz)
            any_init(hz);
        for (uint32_t done = 0; done < frames; done += ANY_PART) {
            uint32_t part = frames - done > ANY_PART ? ANY_PART : frames - done;
            audio_out_write(conv, any_process(in + 2 * done, part, conv));
        }
    } else {
        return false;
    }
    return true;
}

bool replay_audio_active(void)
{
    return pl.active;
}

/* --- AAC : les émissions que Radio France ne publie qu'en M4A. Le modem en envoie les trames une à
 * une, chacune derrière un en-tête ADTS ; le décodeur est FAAD2, celui du DAB+. Il n'y en a qu'un
 * d'ouvert à la fois : celui du direct rend sa mémoire quand celui-ci s'ouvre, et la reprend au
 * retour (replay_audio_release, appelée par la tâche audio). ------------------------------------ */

#define AAC_FRAMES_MAX 2048             /* trames stéréo sorties par une trame AAC */
static NeAACDecHandle adec;
static bool adec_started;
static uint8_t adec_errors;             /* trames refusées de suite */
static int16_t wide[AAC_FRAMES_MAX * 2];    /* une voie recopiée sur les deux */
/* Débit du flux, mesuré sur une seconde de son quand le modem ne l'a pas dit */
static uint32_t est_bytes, est_frames;

static void adec_close(void)
{
    if (adec)
        NeAACDecClose(adec);
    adec = NULL;
    adec_started = false;
    adec_errors = 0;
}

void replay_audio_release(void)
{
    adec_close();
}

/* Longueur de la trame ADTS qui commence en `p`, en-tête compris ; 0 si ce n'en est pas une */
static uint32_t adts_len(const uint8_t *p, uint32_t n)
{
    if (n < 7 || p[0] != 0xFF || (p[1] & 0xF6) != 0xF0)
        return 0;
    uint32_t len = (uint32_t)(p[3] & 3u) << 11 | (uint32_t)p[4] << 3 | p[5] >> 5;
    return len > 7 ? len : 0;
}

/* Cherche dans la fenêtre la première trame ADTS sûre : entière, et suivie d'une autre (ou de la fin
 * du flux). Le son compressé contient çà et là les deux octets d'un début de trame : seul ce qui
 * suit dit si c'en est un. `last` : la fenêtre va jusqu'à la fin du flux ; `full` : elle est pleine.
 * `*skip` : octets à passer avant la trame. Retourne sa longueur ; 0 s'il n'y en a pas de sûre,
 * `*skip` disant alors ce qui peut être jeté (0 : attendre la suite). */
static uint32_t adts_find(const uint8_t *p, uint32_t n, bool last, bool full, uint32_t *skip)
{
    for (uint32_t at = 0; at + 7 <= n; at++) {
        uint32_t len = adts_len(p + at, n - at);
        if (!len)
            continue;
        if (at + len + 2 <= n) {
            if (p[at + len] == 0xFF && (p[at + len + 1] & 0xF6) == 0xF0) {
                *skip = at;
                return len;
            }
            continue;                   /* faux départ */
        }
        if (last) {
            if (at + len == n) {
                *skip = at;             /* dernière trame de l'émission */
                return len;
            }
            continue;                   /* coupée par la fin, ou faux départ */
        }
        if (at == 0 && full)
            continue;                   /* ne tiendrait pas dans la fenêtre : aucune trame n'est si longue */
        *skip = at;                     /* la suite n'est pas encore sous les yeux : on y reviendra */
        return 0;
    }
    *skip = n >= 7 ? n - 6 : 0;         /* rien : seuls les derniers octets peuvent commencer une trame */
    return 0;
}

/* Décode une trame ADTS et la joue. Retourne le nombre de trames stéréo sorties, -1 si elle est
 * inutilisable, -2 si le flux ne peut pas être lu du tout (mémoire, fréquence inconnue). `*hz` :
 * fréquence du son sorti. */
static int aac_play(const uint8_t *frame, uint32_t len, uint32_t *hz)
{
    if (!adec) {
        radio_aac_release();
        adec = NeAACDecOpen();
        if (!adec)
            return -2;
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(adec);
        cfg->outputFormat = FAAD_FMT_16BIT;
        cfg->downMatrix = 0;
        NeAACDecSetConfiguration(adec, cfg);
    }
    if (!adec_started) {
        unsigned long rate;
        unsigned char ch;
        if (NeAACDecInit(adec, (unsigned char *)frame, len, &rate, &ch) < 0) {
            adec_close();               /* il a pu réserver de la mémoire avant de refuser : tout est rendu */
            return -1;
        }
        adec_started = true;
        rs441_init(&rs);
        any.hz = 0;
    }
    NeAACDecFrameInfo info;
    int16_t *out = NeAACDecDecode(adec, &info, (unsigned char *)frame, len);
    if (info.error) {
        /* Une trame abîmée peut laisser le décodeur dans un état où il refuse toutes les suivantes,
         * pourtant saines (il croit y avoir vu une extension SBR) : à la deuxième de suite, il est
         * fermé, et repart de zéro sur la trame d'après. */
        if (++adec_errors >= 2)
            adec_close();
        return -1;
    }
    adec_errors = 0;
    if (!out)
        return 0;                       /* la première trame d'un flux ne sort rien : ce n'est pas une erreur */
    if (info.channels < 1 || info.channels > 2)
        return -2;
    uint32_t frames = info.samples / info.channels;
    if (!frames || frames > AAC_FRAMES_MAX)
        return frames ? -2 : 0;
    if (info.channels == 1) {
        for (uint32_t i = 0; i < frames; i++)
            wide[2 * i] = wide[2 * i + 1] = out[i];
        out = wide;
    }
    *hz = info.samplerate;
    if (!pcm_out(out, frames, info.samplerate))
        return -2;
    return (int)frames;
}

/* Verrou pris. `moved` octets du flux viennent d'être passés ; `sound` : ils ont donné du son. Un
 * flux qui arrive sans que le poste en tire jamais rien (du MPEG couche II annoncé comme du MP3, un
 * AAC d'un profil qu'il ne connaît pas) ne s'entendra pas : au bout de MUTE_S secondes on le dit,
 * plutôt que d'afficher « Connexion… » sans fin, ou de laisser un réveil attendre. Retourne false si
 * l'écoute vient d'être abandonnée. */
static bool heard(uint32_t moved, bool sound)
{
    if (sound) {
        pl.mute = 0;
        pl.playing = true;
        return true;
    }
    pl.mute += moved;
    uint32_t limit = rate_now() * MUTE_S;
    if (pl.mute <= (limit > MUTE_MIN ? limit : MUTE_MIN))
        return true;
    failed(pl.live ? webradio_error_text("FORMAT") : replay_error_text("FORMAT"));
    return false;
}

/* Décode une trame et la joue. Retourne false s'il n'y a rien à faire pour l'instant. */
static bool step(void)
{
    static uint32_t dec_epoch;
    rp_lock();
    if (!pl.active || pl.paused) {
        rp_unlock();
        return false;
    }
    uint32_t ahead = pl.wr - pl.rd, epoch = pl.epoch;
    if (!pl.eof && (pl.buffering ? ahead < rate_now() / 1000u * (pl.playing ? RESTART_MS : START_MS) : ahead < LIN)) {
        if (!pl.buffering && pl.playing) {
            underruns++;
            LOG("replay", "attente de données à %lu s", (unsigned long)(heard_ms() / 1000u));
        }
        if (!pl.buffering)
            pl.last_data = xTaskGetTickCount();   /* le délai d'abandon part d'ici, pas du dernier octet */
        pl.buffering = true;
        rp_unlock();
        return false;
    }
    pl.buffering = false;
    if (pl.live && pl.playing && !pl.eof) {
        uint32_t ms = (uint32_t)((uint64_t)ahead * 1000u / rate_now());
        if (!pl.shifted)
            pl.lead_ms = pl.lead_ms ? (pl.lead_ms * 7u + ms) / 8u : ms;     /* l'avance habituelle de ce flux */
        else if (ms < pl.lead_ms + LIVE_CAUGHT_MS)
            pl.shifted = false;     /* rattrapé : après une longue pause, le serveur a repris au direct */
    }
    if (!ahead) {
        /* Fin de l'émission, une fois que tout est sorti */
        if (audio_out_level() == 0) {
            if (pl.live) {
                failed(webradio_error_text("END"));     /* un flux en direct ne finit pas : le serveur l'a fermé */
            } else if (pl.hold_end) {
                if (!pl.ended) {
                    pl.ended = true;
                    pl.ended_at = xTaskGetTickCount();
                    end_seq++;
                    LOG("replay", "émission terminée, l'épisode suivant est attendu");
                }
            } else {
                pl.active = false;
                end_seq++;
                LOG("replay", "émission terminée");
            }
        }
        rp_unlock();
        return false;
    }
    uint32_t n = ahead < LIN ? ahead : LIN, pos = pl.rd % RING, first = RING - pos;
    if (first > n)
        first = n;
    memcpy(lin, ring + pos, first);
    memcpy(lin + first, ring, n - first);
    bool aac = pl.aac, known = pl.format_known, at_start = pl.rd == 0, live = pl.live;
    bool last = pl.eof && ahead <= LIN;     /* la fenêtre va jusqu'à la fin du flux */
    rp_unlock();

    if (epoch != dec_epoch) {
        dec_epoch = epoch;
        mp3dec_init(&dec);
        rs441_init(&rs);
        any.hz = 0;
        adec_close();               /* le décodeur AAC repartira de zéro sur la première trame trouvée */
        est_bytes = est_frames = 0;
    }
    /* Genre du flux : le modem le dit (« RP INFO … A »). Si son mot n'est pas encore arrivé, le début
     * du flux le montre : un flux AAC commence toujours sur une trame, et l'en-tête ADTS ne ressemble
     * à celui d'aucune trame MP3 (couche 0). */
    if (!known && live) {
        /* un direct est pris en route, pas forcément au début d'une trame : deux trames ADTS qui se
         * suivent, où qu'elles soient sous les yeux du décodeur, et c'est de l'AAC */
        uint32_t lead = 0;
        aac = adts_find(lin, n, last, n == LIN, &lead) != 0;
        known = true;
        rp_lock();
        if (epoch == pl.epoch && pl.active && !pl.format_known) {
            pl.aac = aac;
            pl.format_known = true;
        }
        rp_unlock();
    }
    if (!known) {
        /* une trame ADTS entière dès le premier octet, suivie d'une autre : aucun MP3 ne commence ainsi */
        uint32_t lead = 1;
        aac = at_start && adts_find(lin, n, last, n == LIN, &lead) && lead == 0;
        known = at_start;
        rp_lock();
        if (epoch == pl.epoch && pl.active && !pl.format_known && known) {
            pl.aac = aac;
            pl.format_known = true;
        }
        rp_unlock();
    }
    if (aac) {
        uint32_t skip = 0, hz = 0, len = adts_find(lin, n, last, n == LIN, &skip);
        int got = len ? aac_play(lin + skip, len, &hz) : 0;
        rp_lock();
        if (epoch != pl.epoch || !pl.active) {
            rp_unlock();
            return true;            /* déplacement ou arrêt pendant le décodage */
        }
        if (got == -2) {
            failed(pl.live ? webradio_error_text("FORMAT") : replay_error_text("FORMAT"));
            rp_unlock();
            return false;
        }
        if (!len && !skip) {
            /* une trame commence ici mais sa fin n'est pas arrivée ; à la fin du flux, c'est un reste */
            if (last)
                pl.rd += n;
            rp_unlock();
            return last;
        }
        pl.rd += skip + len;
        if (skip || got < 0)
            bad_frames++;
        if (!heard(skip + len, got > 0)) {
            rp_unlock();
            return false;
        }
        if (got > 0) {
            /* débit, si le modem ne l'a pas dit : celui d'une seconde de son, une trame seule ne
             * le donne pas */
            est_bytes += len;
            est_frames += (uint32_t)got;
            if (!pl.rate && est_frames >= hz)
                pl.rate = (uint32_t)((uint64_t)est_bytes * hz / est_frames);
        }
        rp_unlock();
        return true;
    }
    mp3dec_frame_info_t info;
    int frames = mp3dec_decode_frame(&dec, lin, (int)n, pcm, &info);

    rp_lock();
    if (epoch != pl.epoch || !pl.active) {
        rp_unlock();
        return true;                /* déplacement ou arrêt pendant le décodage */
    }
    uint32_t moved;
    if (info.frame_bytes <= 0) {
        /* Aucune trame dans tout le tampon : des octets qui ne sont pas du son, ou la fin */
        moved = n == LIN ? LIN / 2 : n;
        bad_frames++;
    } else {
        moved = (uint32_t)info.frame_bytes;
        if (!pl.rate && info.bitrate_kbps && frames)
            pl.rate = (uint32_t)info.bitrate_kbps * 125u;
        if (!frames)
            bad_frames++;
    }
    pl.rd += moved;
    if (!heard(moved, frames > 0)) {
        rp_unlock();
        return false;
    }
    rp_unlock();
    if (!frames)
        return true;

    if (info.channels == 1)
        for (int i = frames - 1; i >= 0; i--)
            pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
    /* 44,1 ou 48 kHz pour les émissions de Radio France ; les radios en ligne à bas débit descendent
     * à 22,05 kHz. Plus bas encore, le poste ne sait pas : il le dit, plutôt que de jouer faux. */
    if (!pcm_out(pcm, (uint32_t)frames, (uint32_t)info.hz)) {
        rp_lock();
        if (epoch == pl.epoch && pl.active)
            failed(pl.live ? webradio_error_text("FORMAT") : replay_error_text("FORMAT"));
        rp_unlock();
        return false;
    }
    return true;
}

void replay_audio_pump(void)
{
    /* De la place pour la plus longue sortie d'une trame : 2048 échantillons en AAC, rééchantillonnés.
     * Un nombre de trames borné par appel : des trames passées sans son (flux abîmé) ne doivent pas
     * retenir la tâche audio, qui rappelle cette fonction cinq millisecondes plus tard. */
    for (int i = 0; i < 16 && audio_out_level() < OUT_AHEAD && audio_out_free() >= 2 * RS441_MAX_OUT(1152); i++)
        if (!step())
            break;
}

/* ---------------------------------------------------------------- console */

/* « replay web … » : les radios en ligne depuis la console, sans passer par l'écran */
static void web_shell(const char *cmd, const char *rest)
{
    static webradio_list_t l;        /* hors de la pile de la console */
    static webradio_t w;
    if (cmd && !strcmp(cmd, "find") && rest) {
        webradio_open_find(rest);
        printf("demandé à l'annuaire ; « replay web list » pour voir\n");
    } else if (cmd && !strcmp(cmd, "top")) {
        webradio_open_top();
        printf("demandé à l'annuaire ; « replay web list » pour voir\n");
    } else if (cmd && !strcmp(cmd, "play") && rest) {
        if (webradio_item(atoi(rest) - 1, &w))
            webradio_play(&w);
        else
            printf("pas de numéro %s dans la liste\n", rest);
    } else if (cmd && !strcmp(cmd, "url") && rest) {
        /* une adresse donnée à la main : pour essayer un flux sans passer par l'annuaire */
        memset(&w, 0, sizeof w);
        snprintf(w.name, sizeof w.name, "Essai");
        snprintf(w.url, sizeof w.url, "%s", rest);
        w.codec = 'M';
        if (strlen(rest) < sizeof w.url)
            webradio_play(&w);
        else
            printf("adresse trop longue\n");
    } else if (cmd && !strcmp(cmd, "favs")) {
        uint16_t uid;
        for (int i = 0; webradio_fav_get(i, &w, &uid); i++)
            printf("%3d. n° %u  %s\n     %s\n", i + 1, uid, w.name, w.url);
        printf("%d favorite(s)%s\n", webradio_fav_count(), webradio_last(&w) ? ", dernière écoutée :" : "");
        if (webradio_last(&w))
            printf("     %s\n", w.name);
    } else if (!cmd || !strcmp(cmd, "list")) {
        static const char *const ls[] = {"vide", "en cours", "prête", "échec"};
        webradio_list(&l);
        printf("module %s ; annuaire %s%s%s : %u stations, %u écartées%s%s%s\n", webradio_supported() ? "prêt" : "absent ou trop ancien",
               ls[l.state], l.top ? ", les plus écoutées" : ", « ", l.top ? "" : l.query, l.count, l.hidden,
               l.truncated ? ", davantage" : "", l.error ? " ; " : "", l.error ? l.error : "");
        for (int i = 0; webradio_item(i, &w); i++)
            printf("%3d. %s %3u kbit/s %s  %s\n     %s\n", i + 1, w.codec == 'A' ? "AAC" : "MP3", w.kbps, w.country, w.name, w.url);
    } else {
        printf("replay web [list] | find <nom> | top | play <n> | url <adresse> | favs\n");
    }
}

void replay_shell(const char *sub, const char *arg1, const char *rest)
{
    if (!sub || !strcmp(sub, "status")) {
        static const char *const names[] = {"arrêté", "attente de données", "lecture", "pause"};
        static replay_status_t s;
        static replay_list_t l;
        replay_stats_t k;
        replay_get(&s);
        replay_stats(&k);
        replay_list(&l);
        printf("replay %s  « %s · %s »  %lu/%lu s  avance %lu s\n", names[s.state], s.item.show, s.item.title,
               (unsigned long)s.pos_s, (unsigned long)s.dur_s, (unsigned long)s.ahead_s);
        if (s.live)
            printf("radio en ligne : retard %lu s, %lu s à reculer, titre « %s »\n     %s\n", (unsigned long)s.delay_s,
                   (unsigned long)s.back_s, s.now, s.web.url);
        printf("reçu %lu octets, %s à %lu octets/s, attentes %lu, trames sautées %lu  |  dernier échec : %s\n",
               (unsigned long)k.received, k.aac ? "AAC" : "MP3", (unsigned long)k.rate, (unsigned long)k.underruns,
               (unsigned long)k.bad_frames, s.error[0] ? s.error : "aucun");
        static const char *const ls[] = {"vide", "en cours", "prête", "échec"};
        printf("liste %s : %u émissions, %u sans réécoute%s%s\n", ls[l.state], l.count, l.hidden, l.error ? ", " : "",
               l.error ? l.error : "");
    } else if (!strcmp(sub, "list")) {
        static replay_item_t it;
        for (int i = 0; replay_item(i, &it); i++)
            printf("%3d. %5lu s  %s | %s\n", i + 1, (unsigned long)it.dur_s, it.show, it.title);
    } else if (!strcmp(sub, "play") && arg1) {
        static replay_item_t it;
        if (replay_item(atoi(arg1) - 1, &it))
            replay_play(&it, "");
        else
            printf("pas de numéro %s dans la liste\n", arg1);
    } else if (!strcmp(sub, "seek") && arg1) {
        replay_seek((uint32_t)atoi(arg1));
    } else if (!strcmp(sub, "pause")) {
        replay_pause(true);
    } else if (!strcmp(sub, "resume")) {
        replay_pause(false);
    } else if (!strcmp(sub, "stop")) {
        replay_stop();
    } else if (!strcmp(sub, "web")) {
        web_shell(arg1, rest);
    } else if (!strcmp(sub, "key") && arg1) {
        /* clé de l'Open API, gardée par le modem ; « replay key - » l'oublie */
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "RP KEY %s", arg1);
        printf(rp_send(m) ? "clé envoyée au modem\n" : "modem absent\n");
    } else {
        printf("replay [status] | list | play <n> | seek <s> | pause | resume | stop | key <clé> | web …\n");
    }
    (void)rest;
}
