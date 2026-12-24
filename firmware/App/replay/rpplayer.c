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
    bool aac, format_known;         /* flux AAC (trames ADTS) et non MP3 ; dit par le modem, ou vu au début du flux */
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
/* Le module sait chercher les émissions que Radio France ne publie qu'en AAC (version 0.9.0 ou plus) :
 * on lui dit, une fois après chacune de ses présentations, que cette radio sait les lire. Sans ce mot,
 * il ne les propose pas : une radio plus ancienne ne reçoit que du MP3. */
static bool module_aac, caps_sent;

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
    pl.aac = pl.format_known = false;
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
    st->aac = pl.aac;
}

/* ---------------------------------------------------------------- événements du modem */

bool replay_link_event(const char *m)
{
    unsigned gen = 0;
    unsigned long bytes = 0, rate = 0;
    char code[16] = "", kind[4] = "";
    if (!strncmp(m, "HELLO", 5)) {
        /* Le modem vient de démarrer, ou la liaison de se rétablir : nos numéros ne valent
         * peut-être plus rien. « HELLO bt_modem 0.9.0 cablage A » : sa version dit ce qu'il sait faire. */
        char version[MAJ_VERSION_MAX] = "";
        sscanf(m, "HELLO %*s %11s", version);
        rp_lock();
        module_aac = maj_version(version) >= maj_version("0.9.0");
        caps_sent = false;
        rpcat_invalidate();
        rp_unlock();
        return false;                /* d'autres s'y intéressent aussi */
    }
    if (strncmp(m, "RP ", 3))
        return false;
    rp_lock();
    if (sscanf(m, "RP INFO %u %lu %lu %3s", &gen, &bytes, &rate, kind) >= 3) {
        if (pl.active && gen == pl.gen && rate >= 1000) {
            pl.rate = rate;
            pl.total_ms = (uint32_t)((uint64_t)bytes * 1000u / rate);
            pl.aac = kind[0] == 'A';
            pl.format_known = true;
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
    if (info.channels < 1 || info.channels > 2 || (info.samplerate != 48000 && info.samplerate != 44100))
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
    if (info.samplerate == 48000) {
        audio_out_write(out, frames);
    } else {
        for (uint32_t done = 0; done < frames; done += 1152) {
            uint32_t part = frames - done > 1152 ? 1152 : frames - done;
            audio_out_write(conv, rs441_process(&rs, out + 2 * done, part, conv));
        }
    }
    return (int)frames;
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
    bool aac = pl.aac, known = pl.format_known, at_start = pl.rd == 0;
    bool last = pl.eof && ahead <= LIN;     /* la fenêtre va jusqu'à la fin du flux */
    rp_unlock();

    if (epoch != dec_epoch) {
        dec_epoch = epoch;
        mp3dec_init(&dec);
        rs441_init(&rs);
        adec_close();               /* le décodeur AAC repartira de zéro sur la première trame trouvée */
        est_bytes = est_frames = 0;
    }
    /* Genre du flux : le modem le dit (« RP INFO … A »). Si son mot n'est pas encore arrivé, le début
     * du flux le montre : un flux AAC commence toujours sur une trame, et l'en-tête ADTS ne ressemble
     * à celui d'aucune trame MP3 (couche 0). */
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
            failed("Cette émission est dans un format que le poste ne lit pas");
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
        if (got > 0) {
            pl.playing = true;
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
    /* De la place pour la plus longue sortie d'une trame : 2048 échantillons en AAC, rééchantillonnés.
     * Un nombre de trames borné par appel : des trames passées sans son (flux abîmé) ne doivent pas
     * retenir la tâche audio, qui rappelle cette fonction cinq millisecondes plus tard. */
    for (int i = 0; i < 16 && audio_out_level() < OUT_AHEAD && audio_out_free() >= 2 * RS441_MAX_OUT(1152); i++)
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
