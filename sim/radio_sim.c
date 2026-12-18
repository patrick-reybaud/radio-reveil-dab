/* Radio simulée : même API que la radio de la carte (radio.h), comportement plausible.
 *
 * Au premier lancement, la base de stations est remplie depuis dab_test/stations.json
 * (scan réel fait avec le dongle à Marseille). Les états évoluent avec le temps : démarrage
 * du dongle, accord, écoute ; le texte DLS change toutes les 15 s ; une image de diaporama
 * est générée ; la recherche parcourt les canaux de la bande III.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clock.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"
#include "sim.h"
#include "stations.h"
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
static uint32_t pause_ms;
static uint32_t base_delay_s;
static uint32_t next_dls_ms;
static int song;
static bool tone;
static uint8_t vol_target;
static uint32_t fade_start, fade_ms;
static uint8_t fade_target;
static bool scan_reset, scan_pending;
static uint32_t scan_next_ms;
static uint16_t slide_px[SLIDE_W * SLIDE_H] __attribute__((aligned(64)));
static bool have_slide;

void radio_sim_fast(bool f)
{
    fast = f;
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

static void start_playing(uint32_t now)
{
    rs.state = RADIO_PLAYING;
    playing_since = tune_ms = now;
    base_delay_s = 0;
    rs.paused = false;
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
        uint32_t d = base_delay_s + (rs.paused ? (now - pause_ms) / 1000 : 0);
        rs.delay_s = d > rs.buffer_s ? rs.buffer_s : d;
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

void radio_play(uint16_t sid)
{
    const station_t *st = stations_find(sid);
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
    replay_off();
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
    rs.paused = true;
    pause_ms = platform_millis();
}

void radio_resume(void)
{
    update();
    if (!rs.paused)
        return;
    base_delay_s = rs.delay_s;
    rs.paused = false;
}

void radio_go_live(void)
{
    rs.paused = false;
    base_delay_s = 0;
    rs.delay_s = 0;
}

void radio_seek(int32_t seconds)
{
    update();
    int32_t d = (int32_t)rs.delay_s - seconds;
    if (d < 0)
        d = 0;
    if (d > (int32_t)rs.buffer_s)
        d = (int32_t)rs.buffer_s;
    base_delay_s = (uint32_t)d;
    if (rs.paused)
        pause_ms = platform_millis();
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

/* Sonneries jouées sur la sortie audio du Mac (SDL) : on les entend dans le simulateur */
static SDL_AudioDeviceID audio_dev;
static tone_gen_t snd_main, snd_ov;
static volatile bool snd_main_on, snd_ov_on;
static volatile float snd_ov_gain;
static volatile uint32_t snd_ov_until;

static float vol_to_gain(uint8_t v)
{
    return v ? powf(10.0f, ((float)v - 100.0f) * 0.5f / 20.0f) : 0.0f;
}

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    int16_t *out = (int16_t *)stream;
    uint32_t frames = (uint32_t)len / 4;
    memset(stream, 0, (size_t)len);
    if (snd_main_on)
        tone_render(&snd_main, out, frames, vol_to_gain(rs.volume ? rs.volume : 30));
    if (snd_ov_on && snd_ov_until && (int32_t)(platform_millis() - snd_ov_until) >= 0)
        snd_ov_on = false;
    if (snd_ov_on)
        tone_render(&snd_ov, out, frames, snd_ov_gain);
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
    want.samples = 1024;
    want.callback = audio_cb;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_dev)
        SDL_PauseAudioDevice(audio_dev, 0);
    return audio_dev != 0;
}

void radio_tone(bool on, uint8_t id)
{
    if (on != tone && sim_verbose)
        printf("[radio] sonnerie %s (%s)\n", on ? "MARCHE" : "arrêt", tone_name(id));
    tone = on;
    if (!audio_open())
        return;
    SDL_LockAudioDevice(audio_dev);
    if (on && !snd_main_on)
        tone_init(&snd_main, id, 48000);
    snd_main_on = on;
    SDL_UnlockAudioDevice(audio_dev);
}

void radio_overlay(uint8_t id, uint32_t ms, uint8_t volume)
{
    if (sim_verbose)
        printf("[radio] son superposé %s\n", ms ? tone_name(id) : "arrêt");
    if (!audio_open())
        return;
    SDL_LockAudioDevice(audio_dev);
    if (ms) {
        tone_init(&snd_ov, id, 48000);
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
