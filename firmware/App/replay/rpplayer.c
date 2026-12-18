#include "rpplayer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "log.h"
#include "replay.h"
#include "resample.h"
#include "rpcat.h"
#include "rpchan.h"
#include "semphr.h"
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
#define OUT_AHEAD 4800u             /* 100 ms dans la sortie audio */
#define LIN 4096                    /* ~10 trames sous les yeux du décodeur, pour se synchroniser */
#define DEFAULT_RATE 16000u         /* 128 kbit/s, en attendant de savoir */

static uint8_t ring[RING] RP_BIG;

/* Flux en cours. Positions en octets depuis son début, lui-même à `base_ms` dans l'émission. */
static struct {
    bool active, paused, eof, buffering, filling;
    bool playing;                   /* du son est déjà sorti : un manque est une coupure */
    uint32_t epoch;                 /* change à chaque saut : le décodage en cours est à jeter */
    uint32_t rd, wr;
    uint32_t base_ms, total_ms, rate;
    uint8_t gen;
    TickType_t last_data;
    replay_item_t item;
    char station[49];
} pl;
static uint32_t end_seq, fail_seq, received, underruns, bad_frames;
static const char *fail_text = "";
static bool link_ok;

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
    return link_ok && btlink_send(cmd);
}

uint8_t rp_list_open(void)
{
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
        rpcat_data(p, n);
        return;
    }
    uint32_t pos = pl.wr % RING, first = RING - pos;
    if (first > n)
        first = n;
    memcpy(ring + pos, p, first);
    memcpy(ring, p + first, n - first);
    pl.wr += n;
    received += n;
    pl.last_data = xTaskGetTickCount();
}

static void ch_end(int ch)
{
    if (ch == BL_CH_LIST)
        rpcat_end();
    else
        pl.eof = true;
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
    pl.rd = pl.wr = 0;
    pl.base_ms = sec * 1000u;
    pl.eof = false;
    pl.filling = pl.buffering = true;
    pl.playing = false;
    pl.epoch++;
    pl.last_data = xTaskGetTickCount();
    snprintf(cmd, sizeof cmd, "RP PLAY %lu %lu %u", (unsigned long)pl.item.id, (unsigned long)sec, pl.gen);
    if (!rp_send(cmd))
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
    pl.item = *it;
    snprintf(pl.station, sizeof pl.station, "%s", station);
    pl.rate = 0;
    pl.total_ms = it->dur_s * 1000u;
    request(0);
    rp_unlock();
}

void replay_pause(bool pause)
{
    rp_lock();
    if (pl.active)
        pl.paused = pause;
    pl.last_data = xTaskGetTickCount();
    rp_unlock();
}

void replay_seek(uint32_t sec)
{
    rp_lock();
    if (pl.active) {
        uint32_t ms = sec * 1000u;
        if (pl.total_ms && ms + 2000u > pl.total_ms)
            ms = pl.total_ms > 2000u ? pl.total_ms - 2000u : 0;
        /* Déjà dans le tampon (ce qui vient d'être joué, ou l'avance) : on y va tout de suite */
        int64_t to = ((int64_t)ms - pl.base_ms) * rate_now() / 1000;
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
        st->state = pl.paused ? REPLAY_PAUSED : pl.buffering ? REPLAY_STARTING : REPLAY_PLAYING;
        st->item = pl.item;
        memcpy(st->station, pl.station, sizeof st->station);
        st->dur_s = pl.total_ms / 1000u;
        st->pos_s = heard_ms() / 1000u;
        if (st->dur_s && st->pos_s > st->dur_s)
            st->pos_s = st->dur_s;
        st->ahead_s = (pl.wr - pl.rd) / rate_now();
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
}

/* ---------------------------------------------------------------- événements du modem */

bool replay_link_event(const char *m)
{
    unsigned gen = 0;
    unsigned long bytes = 0, rate = 0;
    char code[16] = "";
    if (!strncmp(m, "HELLO", 5)) {
        /* Le modem vient de démarrer, ou la liaison de se rétablir : nos numéros ne valent
         * peut-être plus rien */
        rp_lock();
        rpcat_invalidate();
        rp_unlock();
        return false;                /* d'autres s'y intéressent aussi */
    }
    if (strncmp(m, "RP ", 3))
        return false;
    rp_lock();
    if (sscanf(m, "RP INFO %u %lu %lu", &gen, &bytes, &rate) == 3) {
        if (pl.active && gen == pl.gen && rate >= 1000) {
            pl.rate = rate;
            pl.total_ms = (uint32_t)((uint64_t)bytes * 1000u / rate);
        }
    } else if (sscanf(m, "RP ERR %u %15s", &gen, code) == 2) {
        if (pl.active && gen == pl.gen) {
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
    /* L'avance est épuisée et plus rien n'arrive : le réseau est perdu pour de bon */
    if (pl.active && !pl.paused && pl.buffering && !pl.eof && now - pl.last_data > pdMS_TO_TICKS(STALL_MS))
        failed(replay_error_text("WIFI"));
    rp_unlock();
}

/* ---------------------------------------------------------------- tâche audio */

static mp3dec_t dec;
static uint8_t lin[LIN];
static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
static int16_t conv[RS441_MAX_OUT(1152) * 2];
static rs441_t rs;

bool replay_audio_active(void)
{
    return pl.active;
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
    if (!ahead) {
        /* Fin de l'émission, une fois que tout est sorti */
        if (audio_out_level() == 0) {
            pl.active = false;
            end_seq++;
            LOG("replay", "émission terminée");
        }
        rp_unlock();
        return false;
    }
    uint32_t n = ahead < LIN ? ahead : LIN, pos = pl.rd % RING, first = RING - pos;
    if (first > n)
        first = n;
    memcpy(lin, ring + pos, first);
    memcpy(lin + first, ring, n - first);
    rp_unlock();

    if (epoch != dec_epoch) {
        dec_epoch = epoch;
        mp3dec_init(&dec);
        rs441_init(&rs);
    }
    mp3dec_frame_info_t info;
    int frames = mp3dec_decode_frame(&dec, lin, (int)n, pcm, &info);

    rp_lock();
    if (epoch != pl.epoch || !pl.active) {
        rp_unlock();
        return true;                /* déplacement ou arrêt pendant le décodage */
    }
    if (info.frame_bytes <= 0) {
        /* Aucune trame dans tout le tampon : des octets qui ne sont pas du son, ou la fin */
        pl.rd += n == LIN ? LIN / 2 : n;
        bad_frames++;
    } else {
        pl.rd += (uint32_t)info.frame_bytes;
        if (!pl.rate && info.bitrate_kbps)
            pl.rate = (uint32_t)info.bitrate_kbps * 125u;
        if (!frames)
            bad_frames++;
        else
            pl.playing = true;
    }
    rp_unlock();
    if (!frames)
        return true;

    if (info.channels == 1)
        for (int i = frames - 1; i >= 0; i--)
            pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
    if (info.hz == 48000) {
        audio_out_write(pcm, (uint32_t)frames);
    } else {
        /* 44,1 kHz pour toutes les émissions. Une autre fréquence serait jouée à la mauvaise
         * hauteur ; aucune n'a été vue. */
        audio_out_write(conv, rs441_process(&rs, pcm, (uint32_t)frames, conv));
    }
    return true;
}

void replay_audio_pump(void)
{
    while (audio_out_level() < OUT_AHEAD && audio_out_free() >= RS441_MAX_OUT(1152))
        if (!step())
            break;
}

/* ---------------------------------------------------------------- console */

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
        printf("reçu %lu octets, %lu octets/s, attentes %lu, trames sautées %lu  |  dernier échec : %s\n",
               (unsigned long)k.received, (unsigned long)k.rate, (unsigned long)k.underruns,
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
    } else if (!strcmp(sub, "key") && arg1) {
        /* clé de l'Open API, gardée par le modem ; « replay key - » l'oublie */
        char m[BL_MSG_MAX];
        snprintf(m, sizeof m, "RP KEY %s", arg1);
        printf(rp_send(m) ? "clé envoyée au modem\n" : "modem absent\n");
    } else {
        printf("replay [status] | list | play <n> | seek <s> | pause | resume | stop | key <clé>\n");
    }
    (void)rest;
}
