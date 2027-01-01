/* Radio simulée : même API que la radio de la carte (radio.h), comportement plausible.
 *
 * Au premier lancement, la base de stations est remplie depuis dab_test/stations.json
 * (scan réel fait avec le dongle à Marseille). Les états évoluent avec le temps : démarrage
 * du dongle, accord, écoute ; le texte DLS change toutes les 15 s ; une image de diaporama
 * est générée ; la recherche parcourt les canaux de la bande III.
 *
 * La radio s'entend : un air synthétique, ou le fichier désigné par SIM_WAV (16 bits, 48 kHz), passe
 * par le moteur d'effets de la carte (App/audio/fx.c) comme le fait sa tâche audio. Pause, différé,
 * sauts de 10 s et effets s'essaient donc à l'oreille sur le Mac.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clock.h"
#include "fx.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"
#include "sim.h"
#include "stations.h"
#include "sons.h"
#include "tones.h"

#include <SDL.h>

#define CATALOG_MAX 200
#define SLIDE_W 320
#define SLIDE_H 240

static const uint32_t band3_khz[] = {
    174928, 176640, 178352, 180064, 181936, 183648, 185360, 187072, 188928, 190640, 192352,
    194064, 195936, 197648, 199360, 201072, 202928, 204640, 206352, 208064, 209936, 210096,
    211648, 213360, 215072, 216928, 217088, 218640, 220352, 222064, 223936, 224096, 225648,
    227360, 229072, 230784, 232496, 234208, 235776, 237488, 239200,
};
#define BAND3_COUNT (int)(sizeof(band3_khz) / sizeof(band3_khz[0]))

static const struct { const char *artist, *title; } songs[] = {
    { "Miles Davis", "So What" },
    { "Édith Piaf", "La Vie en rose" },
    { "Christine and the Queens", "Saint Claude" },
    { "Nina Simone", "Feeling Good" },
    { "Stromae", "Alors on danse" },
    { "Angèle", "Balance ton quoi" },
    { "Françoise Hardy", "Comment te dire adieu" },
    { "Daft Punk", "Get Lucky (feat. Pharrell Williams & Nile Rodgers)" },
};
#define SONG_COUNT (int)(sizeof(songs) / sizeof(songs[0]))

static station_t catalog[CATALOG_MAX];
static int catalog_n;

bool sim_verbose = true;
static bool fast;

static radio_status_t rs;
static uint32_t phase_until;        /* fin de l'état transitoire en cours */
static uint32_t playing_since;
static uint32_t tune_ms;
static uint32_t next_dls_ms;
static int song;
static bool tone;
static uint8_t vol_target;
static uint32_t fade_start, fade_ms;
static uint8_t fade_target;
/* Allumage et extinction en douceur, comme sur la carte (radio.c). Sans sortie son (captures d'écran), rien
 * n'avance : l'extinction reste « en cours » jusqu'à radio_stop(). */
enum { EASE_NONE, EASE_ARMED, EASE_UP, EASE_DOWN, EASE_HUSH };
static volatile int ease;
static volatile uint32_t ease_start;
static volatile uint32_t ease_ms;
static bool scan_reset, scan_pending;
static uint32_t scan_next_ms;
static uint16_t slide_px[SLIDE_W * SLIDE_H] __attribute__((aligned(64)));
static bool have_slide;

void radio_sim_fast(bool f)
{
    fast = f;
}

/* --- Son de la radio, par le moteur d'effets ------------------------------------------------ */

#define SND_RATE 48000
#define SND_AU 1920                 /* trames par unité décodée, comme en HE-AAC à 48 kHz */
#define SND_LIVE (SND_RATE * FX_LIVE_MS / 1000)

static SDL_AudioDeviceID audio_dev;
static bool snd_on;                 /* une station est en écoute */
static uint64_t snd_src;            /* trames de la source déjà couchées sur la bande */
static uint64_t snd_sent;           /* trames émises par « l'émetteur » : il avance au rythme de l'écoute */
static double snd_key = 1.0;        /* transposition de l'air, selon la station */
static int16_t *snd_wav;
static uint64_t snd_wav_frames;
static uint32_t snd_pump_ms;

static void snd_lock(void)
{
    if (audio_dev)
        SDL_LockAudioDevice(audio_dev);
}

static void snd_unlock(void)
{
    if (audio_dev)
        SDL_UnlockAudioDevice(audio_dev);
}

/* Air synthétique : accords tenus, notes piquées, un souffle rythmé. De quoi entendre une hauteur
 * qui change, un sens de lecture, une boucle. */
static void snd_source(uint64_t i, int16_t *l, int16_t *r)
{
    if (snd_wav) {
        *l = snd_wav[2 * (i % snd_wav_frames)];
        *r = snd_wav[2 * (i % snd_wav_frames) + 1];
        return;
    }
    static const double chords[4][3] = {{220.0, 261.63, 329.63}, {174.61, 220.0, 261.63},
                                        {196.0, 246.94, 293.66}, {164.81, 207.65, 246.94}};
    static const double melody[8] = {659.25, 587.33, 523.25, 587.33, 659.25, 783.99, 659.25, 493.88};
    double t = (double)i / SND_RATE, beat = t * 2.0, w = 2 * M_PI * snd_key * t;
    int bar = (int)(t / 2.0) % 4, note = (int)beat % 8;
    double v = 0, nt = beat - floor(beat);
    for (int k = 0; k < 3; k++)
        v += 0.12 * sin(w * chords[bar][k]) + 0.04 * sin(2 * w * chords[bar][k]);
    double m = exp(-nt * 5.0) * (sin(w * melody[note]) + 0.3 * sin(3 * w * melody[note]));
    uint32_t h = (uint32_t)i * 2654435761u;
    h ^= h >> 13;
    double hat = (nt > 0.5 && nt < 0.56) ? ((double)(h & 0xFFFF) / 32768.0 - 1.0) * 0.12 : 0;
    *l = (int16_t)lrint(20000.0 * (v + 0.30 * m + hat));
    *r = (int16_t)lrint(20000.0 * (v + 0.22 * m - hat));
}

static void snd_load_wav(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[12];
    uint16_t ch = 0, bits = 0;
    uint32_t sr = 0;
    if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        printf("[radio] SIM_WAV : %s n'est pas un fichier WAV lisible\n", path);
        if (f)
            fclose(f);
        return;
    }
    for (uint8_t c[8]; fread(c, 1, 8, f) == 8;) {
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
            if (bits != 16 || sr != SND_RATE || (ch != 1 && ch != 2)) {
                printf("[radio] SIM_WAV : il faut du 16 bits à 48 kHz, mono ou stéréo\n");
                break;
            }
            uint64_t n = len / (2u * ch);
            if (n > (uint64_t)SND_RATE * 600)
                n = (uint64_t)SND_RATE * 600;
            int16_t *raw = malloc(n * 2 * ch), *pcm = malloc(n * 4);
            n = fread(raw, 2u * ch, n, f);
            for (uint64_t i = 0; i < n; i++) {
                pcm[2 * i] = raw[i * ch];
                pcm[2 * i + 1] = raw[i * ch + ch - 1];
            }
            free(raw);
            if (n > SND_RATE) {
                snd_wav = pcm;
                snd_wav_frames = n;
                printf("[radio] la radio joue %s (%.0f s, en boucle)\n", path, (double)n / SND_RATE);
            }
            break;
        } else {
            fseek(f, (long)(len + (len & 1)), SEEK_CUR);
        }
    }
    fclose(f);
}

static uint64_t snd_waiting(void)   /* reçu de l'émetteur, pas encore décodé : la file différée */
{
    return snd_sent > snd_src ? snd_sent - snd_src : 0;
}

/* Ce que fait la tâche audio de la carte, effets en service : la bande reçoit le son une demi-seconde
 * en avance sur la tête, pas plus vite que l'émetteur ne l'envoie, et la tête alimente la sortie.
 * `out` peut être NULL (pas de sortie son : captures d'écran). */
static void snd_pump(int16_t *out, uint32_t frames)
{
    static int16_t au[SND_AU * 2], sink[1024 * 2];
    while (frames) {
        uint32_t n = frames < 1024 ? frames : 1024;
        snd_sent += n;
        while (fx_ahead() < SND_RATE / 2 && snd_waiting() >= SND_AU) {
            for (uint32_t i = 0; i < SND_AU; i++)
                snd_source(snd_src + i, &au[2 * i], &au[2 * i + 1]);
            fx_tape_write(au, SND_AU);
            snd_src += SND_AU;
        }
        uint64_t q = snd_waiting();
        fx_set_reserve(q > 1u << 30 ? 1u << 30 : (uint32_t)q);
        fx_set_hold(rs.paused);
        fx_render(out ? out : sink, n);
        if (out)
            out += 2 * n;
        frames -= n;
    }
}

static void snd_start(void)
{
    snd_lock();
    fx_tape_reset(SND_RATE);
    fx_engage(0);
    snd_src = 0;
    snd_sent = SND_LIVE;
    snd_key = pow(2.0, (double)(rs.sid % 7) / 12.0);
    snd_pump_ms = platform_millis();
    snd_on = true;
    snd_unlock();
}

/* --- Catalogue (stations.json) ------------------------------------------- */

static const char *json_value(const char *obj, const char *end, const char *key)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(obj, pat);
    if (!p || p > end)
        return NULL;
    p = strchr(p + strlen(pat), ':');
    if (!p || p > end)
        return NULL;
    p++;
    while (isspace((unsigned char)*p))
        p++;
    return p;
}

static void json_str(const char *obj, const char *end, const char *key, char *out, size_t n)
{
    const char *p = json_value(obj, end, key);
    out[0] = 0;
    if (!p || *p != '"')
        return;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) {
        if (*p == '\\' && p[1])
            p++;
        out[i++] = *p++;
    }
    out[i] = 0;
}

static long json_num(const char *obj, const char *end, const char *key, int base)
{
    const char *p = json_value(obj, end, key);
    if (!p)
        return 0;
    if (*p == '"')
        p++;
    return strtol(p, NULL, base);
}

static uint8_t guess_pty(const char *label)
{
    static const struct { const char *word; uint8_t pty; } map[] = {
        { "JAZZ", 24 }, { "FIP", 24 }, { "CLASS", 14 }, { "MUSIQUE", 14 }, { "INFO", 1 },
        { "INTER", 3 }, { "CULTURE", 7 }, { "ROCK", 11 }, { "NOVA", 10 }, { "NOSTALGIE", 27 },
        { "RIRE", 9 }, { "SPORT", 4 }, { "CHERIE", 10 }, { "RTL", 3 }, { "GENERATIONS", 10 },
    };
    char up[24];
    size_t i;
    for (i = 0; label[i] && i < sizeof(up) - 1; i++)
        up[i] = (char)toupper((unsigned char)label[i]);
    up[i] = 0;
    for (unsigned k = 0; k < sizeof(map) / sizeof(map[0]); k++)
        if (strstr(up, map[k].word))
            return map[k].pty;
    return 10;
}

static void load_catalog(void)
{
    FILE *f = fopen(SIM_STATIONS_JSON, "rb");
    if (!f) {
        printf("[radio] %s introuvable : aucune station simulée\n", SIM_STATIONS_JSON);
        return;
    }
    static char buf[256 * 1024];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    for (const char *p = strchr(buf, '{'); p && catalog_n < CATALOG_MAX; p = strchr(p + 1, '{')) {
        const char *end = strchr(p, '}');
        if (!end)
            break;
        char type[8];
        json_str(p, end, "type", type, sizeof(type));
        station_t *s = &catalog[catalog_n];
        memset(s, 0, sizeof(*s));
        json_str(p, end, "label", s->label, sizeof(s->label));
        json_str(p, end, "ensemble", s->ensemble, sizeof(s->ensemble));
        s->sid = (uint16_t)json_num(p, end, "sid", 16);
        s->eid = (uint16_t)json_num(p, end, "eid", 16);
        s->khz = (uint32_t)json_num(p, end, "khz", 10);
        s->subch = (uint8_t)json_num(p, end, "subch", 10);
        s->bitrate = (uint16_t)json_num(p, end, "bitrate", 10);
        s->ascty = strcmp(type, "DAB+") ? 0 : 63;
        long sig = json_num(p, end, "signal", 10);
        s->signal = (uint8_t)(sig >= 100 ? 0 : 100 - sig);
        s->pty = guess_pty(s->label);
        snprintf(s->short_label, sizeof(s->short_label), "%.8s", s->label);
        if (s->sid)
            catalog_n++;
        p = end;
    }
}

static void merge_channel(uint32_t khz)
{
    station_t list[64];
    uint16_t eids[8];
    int ne = 0;
    for (int i = 0; i < catalog_n; i++) {
        if (catalog[i].khz != khz)
            continue;
        bool known = false;
        for (int k = 0; k < ne; k++)
            known |= eids[k] == catalog[i].eid;
        if (!known && ne < 8)
            eids[ne++] = catalog[i].eid;
    }
    for (int k = 0; k < ne; k++) {
        int n = 0;
        for (int i = 0; i < catalog_n && n < 64; i++)
            if (catalog[i].eid == eids[k])
                list[n++] = catalog[i];
        stations_merge_ensemble(eids[k], list, n);
    }
}

static void seed_presets(void)
{
    static const char *const wanted[] = {
        "FIP", "FRANCE INTER", "FRANCE CULTURE", "NOVA", "ICI PROVENCE", "FRANCE MUSIQUE" };
    settings_t *s = settings_get();
    for (int i = 0; i < PRESETS_MAX; i++)
        if (s->presets[i])
            return;
    int n = 0;
    for (unsigned w = 0; w < 6; w++) {
        for (int i = 0; i < stations_count(); i++) {
            const station_t *st = stations_get(i);
            if (!strcasecmp(st->label, wanted[w])) {
                s->presets[n++] = st->sid;
                break;
            }
        }
    }
    for (int i = 0; n < 6 && i < stations_count(); i++)
        s->presets[n++] = stations_get(i)->sid;
    settings_save();
}

void radio_init(void)
{
    fx_init();
    if (getenv("SIM_WAV"))
        snd_load_wav(getenv("SIM_WAV"));
    stations_init();
    load_catalog();
    if (stations_count() == 0 && catalog_n) {
        for (int c = 0; c < BAND3_COUNT; c++)
            merge_channel(band3_khz[c]);
        stations_save();
        printf("[radio] %d stations chargées depuis stations.json\n", stations_count());
    }
    seed_presets();
    rs.state = RADIO_OFF;
    rs.volume = settings_get()->volume;
    rs.dongle_fw = 10;
    strcpy(rs.dongle_id, "C2W");
    rs.scan_total = BAND3_COUNT;
}

/* --- Simulation ---------------------------------------------------------- */

static void make_slide(void)
{
    /* Pochette fictive : fond dégradé et disque, teintes selon la station et le morceau */
    uint32_t seed = rs.sid * 2654435761u + (uint32_t)song * 40503u;
    int r0 = 60 + (int)(seed >> 8 & 0x7F), g0 = 40 + (int)(seed >> 16 & 0x7F), b0 = 60 + (int)(seed >> 24 & 0x7F);
    for (int y = 0; y < SLIDE_H; y++) {
        for (int x = 0; x < SLIDE_W; x++) {
            int r = r0 * (SLIDE_W + x) / (2 * SLIDE_W), g = g0 * (SLIDE_H + y) / (2 * SLIDE_H), b = b0;
            int dx = x - SLIDE_W * 3 / 5, dy = y - SLIDE_H / 2, d2 = dx * dx + dy * dy;
            if (d2 < 95 * 95) {                 /* disque vinyle */
                int groove = (d2 / 260) % 3 == 0 ? 14 : 0;
                r = g = b = 18 + groove;
                if (d2 < 32 * 32) {             /* étiquette */
                    r = 255 - r0 / 2, g = 200 - g0 / 3, b = 80;
                }
                if (d2 < 16)
                    r = g = b = 10;
            }
            slide_px[y * SLIDE_W + x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    }
    have_slide = true;
    rs.slide_seq++;
}

static void next_text(uint32_t now)
{
    song = (song + 1) % (SONG_COUNT + 1);
    if (song == SONG_COUNT) {
        snprintf(rs.dls, sizeof(rs.dls), "Vous écoutez %s en DAB+ — la radio numérique, en qualité CD", rs.label);
        rs.artist[0] = rs.title[0] = 0;
    } else {
        snprintf(rs.artist, sizeof(rs.artist), "%s", songs[song].artist);
        snprintf(rs.title, sizeof(rs.title), "%s", songs[song].title);
        snprintf(rs.dls, sizeof(rs.dls), "%s - %s", songs[song].artist, songs[song].title);
        make_slide();
    }
    rs.dls_seq++;
    next_dls_ms = now + 15000;
}

static bool audio_open(void);

static void start_playing(uint32_t now)
{
    rs.state = RADIO_PLAYING;
    playing_since = tune_ms = now;
    rs.paused = false;
    audio_open();
    snd_start();
    have_slide = false;
    rs.slide_seq++;
    song = (int)(rs.sid % (SONG_COUNT + 1));
    next_text(now);
    if (settings_get()->auto_time)
        clock_set_utc(clock_utc(), 0, true);
}

static void update_scan(uint32_t now)
{
    if (now < scan_next_ms)
        return;
    uint32_t khz = band3_khz[rs.scan_index];
    snprintf(rs.channel, sizeof(rs.channel), "%s", dab_channel_name(khz));
    for (int i = 0; i < catalog_n; i++)
        if (catalog[i].khz == khz)
            rs.scan_found++;
    merge_channel(khz);
    if (rs.scan_index + 1 >= BAND3_COUNT) {
        stations_save();
        rs.state = RADIO_OFF;
        rs.sid = 0;
        rs.channel[0] = 0;
        return;
    }
    rs.scan_index++;
    scan_next_ms = now + (fast ? 0 : 200);
}

static void update(void)
{
    uint32_t now = platform_millis();
    switch (rs.state) {
    case RADIO_STARTING:
        if (now >= phase_until) {
            if (scan_pending) {
                scan_pending = false;
                rs.state = RADIO_SCANNING;
                if (scan_reset)
                    stations_clear();
                scan_next_ms = now;
            } else if (getenv("SIM_NO_DAB")) {
                /* SIM_NO_DAB=absent : récepteur absent du port ; SIM_NO_DAB=signal : rien ne se capte */
                rs.state = !strcmp(getenv("SIM_NO_DAB"), "signal") ? RADIO_NO_SIGNAL : RADIO_ERROR;
            } else {
                rs.state = RADIO_TUNING;
                phase_until = now + (fast ? 0 : 800);
            }
        }
        break;
    case RADIO_TUNING:
        if (now >= phase_until)
            start_playing(now);
        break;
    case RADIO_SCANNING:
        update_scan(now);
        break;
    case RADIO_PLAYING:
        if (now >= next_dls_ms)
            next_text(now);
        {
            const station_t *st = stations_find(rs.sid);
            int base = st ? st->signal : 80;
            int wobble = (int)((now / 700) % 11) - 5;
            int sig = base + wobble;
            rs.signal = (uint8_t)(sig < 0 ? 0 : sig > 100 ? 100 : sig);
            uint32_t ms = now - playing_since;
            rs.au_ok = ms / 40;
            rs.au_bad = ms / 90000 + (rs.signal < 60 ? ms / 20000 : 0);
            rs.rs_fixed = ms / 300;
            rs.rs_failed = rs.au_bad / 2;
            rs.sync_lost = rs.au_bad / 4;
        }
        break;
    default:
        break;
    }
    if (rs.state == RADIO_PLAYING) {
        uint32_t buffered = (now - tune_ms) / 1000;
        rs.buffer_s = buffered > 24 * 60 ? 24 * 60 : buffered;
        /* Sans sortie son (captures d'écran), le moteur avance ici, au rythme de l'horloge */
        if (!audio_dev && snd_on) {
            uint32_t ms = now - snd_pump_ms;
            snd_pump(NULL, (ms > 500 ? 500 : ms) * (SND_RATE / 1000));
        }
        snd_pump_ms = now;
        /* Retard sur le direct : ce qui attend sur la bande et dans la file, comme sur la carte */
        snd_lock();
        uint64_t late = snd_waiting() + fx_ahead();
        snd_unlock();
        rs.delay_s = !rs.paused && late < 2 * SND_LIVE ? 0 : (uint32_t)(late / SND_RATE);
        if (rs.buffer_s < rs.delay_s)
            rs.buffer_s = rs.delay_s;
    } else {
        rs.buffer_s = rs.delay_s = 0;
    }
    if (fade_ms) {
        uint32_t t = now - fade_start;
        if (t >= fade_ms) {
            rs.volume = fade_target;
            fade_ms = 0;
        } else {
            rs.volume = (uint8_t)(fade_target * t / fade_ms);
        }
    }
}

/* --- API ----------------------------------------------------------------- */

void radio_get_status(radio_status_t *st)
{
    update();
    *st = rs;
}

static void ease_yield(void)     /* autre chose va jouer : une extinction en douceur n'a plus lieu */
{
    if (ease == EASE_DOWN || ease == EASE_HUSH)
        ease = EASE_NONE;
}

void radio_soft_start(uint16_t ms)
{
    ease_ms = ms;
    ease_start = platform_millis();
    ease = ms ? EASE_ARMED : EASE_NONE;
    if (sim_verbose && ms)
        printf("[radio] allumage en douceur : le son montera en %u ms\n", ms);
}

void radio_fade_out(uint16_t ms)
{
    if (!ms) {
        ease_yield();
        return;
    }
    if (ease == EASE_ARMED) {
        ease = EASE_HUSH;
    } else if (ease != EASE_DOWN && ease != EASE_HUSH) {
        uint32_t now = platform_millis(), up = now - ease_start, back = 0;
        if (ease == EASE_UP && ease_ms && up < ease_ms)
            back = (uint32_t)ms * (ease_ms - up) / ease_ms;
        ease_ms = ms;
        ease_start = now - back;
        ease = EASE_DOWN;
    }
    if (sim_verbose)
        printf("[radio] extinction en douceur : le son descend en %u ms\n", ms);
}

void radio_play(uint16_t sid)
{
    const station_t *st = stations_find(sid);
    ease_yield();
    replay_stop();
    if (!st)
        return;
    update();
    if (rs.sid == sid && (rs.state == RADIO_PLAYING || rs.state == RADIO_TUNING || rs.state == RADIO_STARTING))
        return;
    uint32_t now = platform_millis();
    bool cold = rs.state == RADIO_OFF || rs.state == RADIO_ERROR;
    rs.sid = sid;
    snprintf(rs.label, sizeof(rs.label), "%s", st->label);
    snprintf(rs.ensemble, sizeof(rs.ensemble), "%s", st->ensemble);
    snprintf(rs.channel, sizeof(rs.channel), "%s", dab_channel_name(st->khz));
    rs.pty = st->pty;
    rs.bitrate = st->bitrate;
    snprintf(rs.format, sizeof(rs.format), "HE-AAC 48 kHz stéréo");
    rs.dls[0] = rs.artist[0] = rs.title[0] = 0;
    rs.signal = 0;
    rs.au_ok = rs.au_bad = rs.rs_fixed = rs.rs_failed = rs.sync_lost = 0;
    have_slide = false;
    rs.slide_seq++;
    scan_pending = false;
    rs.state = cold ? RADIO_STARTING : RADIO_TUNING;
    phase_until = now + (fast ? 0 : cold ? 2500 : 700);
    if (sim_verbose)
        printf("[radio] lecture %s (%s)\n", st->label, rs.channel);
}

void radio_stop(void)
{
    ease = EASE_NONE;
    replay_off();
    fx_reset();
    snd_lock();
    snd_on = false;
    snd_unlock();
    if (rs.state != RADIO_OFF && sim_verbose)
        printf("[radio] arrêt\n");
    rs.state = RADIO_OFF;
    rs.sid = 0;
    rs.paused = false;
    rs.label[0] = rs.ensemble[0] = rs.channel[0] = rs.format[0] = 0;
    rs.dls[0] = rs.artist[0] = rs.title[0] = 0;
    have_slide = false;
}

void radio_set_volume(uint8_t volume)
{
    fade_ms = 0;
    vol_target = volume;
    rs.volume = volume;
}

void radio_fade_in(uint8_t volume, uint16_t seconds)
{
    ease = EASE_NONE;       /* la montée d'un réveil : ni fondu d'allumage par-dessus, ni silence d'une extinction */
    fade_target = volume;
    vol_target = volume;
    fade_start = platform_millis();
    fade_ms = seconds * 1000u;
    if (!fade_ms)
        rs.volume = volume;
    else
        rs.volume = 0;
    if (sim_verbose)
        printf("[radio] montée du son jusqu'à %u en %u s\n", volume, seconds);
}

void radio_mute(bool mute)
{
    rs.muted = mute;
}

/* Le simulateur n'a pas de son : l'égaliseur se règle et se dessine, rien de plus */
void radio_eq_update(void)
{
}

void radio_pause(void)
{
    update();
    if (rs.state != RADIO_PLAYING || rs.paused)
        return;
    rs.paused = true;       /* la tête de la bande s'arrête (snd_pump) ; l'émetteur, lui, continue */
}

void radio_resume(void)
{
    update();
    rs.paused = false;
}

void radio_go_live(void)
{
    snd_lock();
    rs.paused = false;
    snd_src = snd_sent;     /* la file différée saute au direct… */
    fx_tape_cut();          /* … et la bande est coupée, la tête à son bout */
    snd_unlock();
    rs.delay_s = 0;
}

void radio_seek(int32_t seconds)
{
    update();
    snd_lock();
    int32_t rest = fx_jump(seconds * SND_RATE);
    if (rest > 0) {
        /* en avant, plus loin que ce qui est décodé : la file différée saute le reste */
        uint64_t q = snd_waiting();
        snd_src += (uint64_t)rest < q ? (uint64_t)rest : q;
        fx_tape_cut();
    } else if (rest < 0) {
        /* en arrière, plus loin que ce que la bande contient : la file différée recule d'autant */
        uint64_t back = fx_ahead() + (uint64_t)-rest;
        snd_src = snd_src > back ? snd_src - back : 0;
        fx_tape_cut();
    }
    snd_unlock();
}

void radio_scan_start(bool reset)
{
    radio_stop();
    scan_reset = reset;
    scan_pending = true;
    rs.scan_index = 0;
    rs.scan_found = 0;
    rs.scan_total = BAND3_COUNT;
    rs.state = RADIO_STARTING;
    phase_until = platform_millis() + (fast ? 1 : 1500);
    if (sim_verbose)
        printf("[radio] recherche %s\n", reset ? "depuis zéro" : "(fusion)");
}

void radio_scan_cancel(void)
{
    if (rs.state == RADIO_SCANNING || rs.state == RADIO_STARTING) {
        stations_save();
        rs.state = RADIO_OFF;
        rs.channel[0] = 0;
    }
}

void radio_sync_time(void)
{
    if (sim_verbose)
        printf("[radio] remise à l'heure par le DAB (simulée)\n");
}

/* Radio et sonneries jouées sur la sortie audio du Mac (SDL) : on les entend dans le simulateur */
static ring_voice_t snd_main, snd_ov;      /* sonnerie du poste ou fichier de l'utilisateur (sons.h) */
static volatile bool snd_main_on, snd_ov_on;
static volatile float snd_ov_gain;
static volatile uint32_t snd_ov_until;

static float vol_to_gain(uint8_t v)
{
    return v ? powf(10.0f, ((float)v - 100.0f) * 0.5f / 20.0f) : 0.0f;
}

/* Le volume vu à travers le fondu d'allumage ou d'extinction (dans la tâche du son) */
static uint8_t eased(uint8_t v)
{
    uint32_t t = platform_millis() - ease_start, ms = ease_ms ? ease_ms : 1;
    switch (ease) {
    case EASE_ARMED:
        if (snd_on) {       /* le premier son sort : la montée part d'ici */
            ease_start = platform_millis();
            ease = EASE_UP;
        }
        return 0;
    case EASE_UP:
        if (t < ms)
            return (uint8_t)(v * t / ms);
        ease = EASE_NONE;
        return v;
    case EASE_DOWN:
        if (t < ms)
            return (uint8_t)(v * (ms - t) / ms);
        ease = EASE_HUSH;
        return 0;
    case EASE_HUSH:
        return 0;
    default:
        return v;
    }
}

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    int16_t *out = (int16_t *)stream;
    uint32_t frames = (uint32_t)len / 4;
    memset(stream, 0, (size_t)len);
    if (snd_on) {
        /* La radio : le moteur avance même quand une sonnerie la remplace ou qu'elle est muette */
        snd_pump(out, frames);
        float g = rs.muted || snd_main_on ? 0.0f : vol_to_gain(eased(rs.volume));
        if (snd_ov_on)
            g *= 0.25f;     /* elle s'efface sous le minuteur, comme sur la carte */
        for (uint32_t i = 0; i < 2 * frames; i++)
            out[i] = (int16_t)((float)out[i] * g);
    }
    if (snd_main_on)
        ring_voice_render(&snd_main, out, frames, vol_to_gain(rs.volume ? rs.volume : 30));
    if (snd_ov_on && snd_ov_until && (int32_t)(platform_millis() - snd_ov_until) >= 0)
        snd_ov_on = false;
    if (snd_ov_on)
        ring_voice_render(&snd_ov, out, frames, snd_ov_gain);
}

static bool audio_open(void)
{
    if (fast)
        return false;   /* captures d'écran : pas de son */
    if (audio_dev)
        return true;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
        return false;
    SDL_AudioSpec want = {0}, have;
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;     /* 11 ms : le scratch doit répondre au doigt */
    want.callback = audio_cb;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_dev)
        SDL_PauseAudioDevice(audio_dev, 0);
    return audio_dev != 0;
}

bool radio_tone_active(void)
{
    return tone || snd_ov_on;
}

void radio_tone(bool on, uint8_t id)
{
    if (on)
        ease = EASE_NONE;
    if (on != tone && sim_verbose)
        printf("[radio] sonnerie %s (%s)\n", on ? "MARCHE" : "arrêt", ring_name(id));
    tone = on;
    if (!audio_open())
        return;
    SDL_LockAudioDevice(audio_dev);
    if (on && !snd_main_on)
        ring_voice_init(&snd_main, id, 48000);
    snd_main_on = on;
    SDL_UnlockAudioDevice(audio_dev);
}

void radio_overlay(uint8_t id, uint32_t ms, uint8_t volume)
{
    if (sim_verbose)
        printf("[radio] son superposé %s\n", ms ? ring_name(id) : "arrêt");
    if (!audio_open())
        return;
    SDL_LockAudioDevice(audio_dev);
    if (ms) {
        ring_voice_init(&snd_ov, id, 48000);
        snd_ov_gain = vol_to_gain(volume);
        snd_ov_until = ms == RADIO_OVERLAY_FOREVER ? 0 : (platform_millis() + ms) | 1;
    }
    snd_ov_on = ms != 0;
    SDL_UnlockAudioDevice(audio_dev);
}

bool radio_get_slide(const uint16_t **pixels, uint16_t *w, uint16_t *h)
{
    if (!have_slide || rs.state != RADIO_PLAYING)
        return false;
    *pixels = slide_px;
    *w = SLIDE_W;
    *h = SLIDE_H;
    return true;
}
