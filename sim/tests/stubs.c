#include "stubs.h"

#include <string.h>

#include "app.h"
#include "audio_out.h"
#include "btctl.h"
#include "clock.h"
#include "duoctl.h"
#include "platform.h"
#include "replay.h"
#include "storage_backend.h"

void duoctl_init(void) {}      /* le profil des enceintes : tests/duo */
duoctl_status_t fake_duo;
void duoctl_get(duoctl_status_t *out) { *out = fake_duo; }
bool fake_paused;

int64_t fake_utc;
uint32_t fake_ms = 1000;
radio_state_t fake_radio_state = RADIO_PLAYING;
uint16_t fake_playing_sid;
bool fake_muted, fake_tone;
int fake_fade_calls, fake_play_calls, fake_low_power_calls;
int fake_low_power_level = -1, fake_backlight = -1;
uint8_t fake_volume;
int64_t fake_wakeup;
int64_t fake_alarm_mark;
bool fake_clock_set = true;
int64_t fake_dab_sync;
int fake_sync_calls;

void fake_advance(uint32_t seconds)
{
    for (uint32_t i = 0; i < seconds * 5; i++) {
        fake_ms += 200;
        if (i % 5 == 4)
            fake_utc++;
        app_tick();
    }
}

/* Horloge */
int64_t clock_utc(void) { return fake_utc; }
void clock_set_utc(int64_t utc, uint16_t ms, bool from_dab) { (void)ms; (void)from_dab; fake_utc = utc; }
bool clock_is_set(void) { return fake_clock_set; }
int64_t clock_last_dab_sync(void) { return fake_dab_sync; }

/* Plateforme */
uint32_t platform_millis(void) { return fake_ms; }
void platform_backlight(uint8_t percent) { fake_backlight = percent; }
void platform_low_power(platform_lp_t level) { fake_low_power_level = (int)level; fake_low_power_calls++; }
void platform_set_wakeup(int64_t utc) { fake_wakeup = utc; }
int64_t platform_alarm_mark(void) { return fake_alarm_mark; }
void platform_set_alarm_mark(int64_t utc) { fake_alarm_mark = utc; }
const char *platform_version(void) { return "test"; }
const char *platform_version_number(void) { return "0.0.0"; }
uint32_t platform_uptime_ms(void) { return fake_ms; }
void platform_click(void) {}

/* Stockage en mémoire */
static uint8_t store[8][32768 + 64];
static size_t store_len[8];
size_t storage_read(store_key_t key, void *buf, size_t max)
{
    size_t n = store_len[key] < max ? store_len[key] : max;
    memcpy(buf, store[key], n);
    return n;
}
bool storage_write(store_key_t key, const void *buf, size_t len)
{
    memcpy(store[key], buf, len);
    store_len[key] = len;
    return true;
}

/* Radio */
static radio_status_t rs;
void radio_init(void) {}
void radio_get_status(radio_status_t *st)
{
    rs.sid = fake_playing_sid;
    rs.state = fake_playing_sid ? fake_radio_state : RADIO_OFF;
    rs.muted = fake_muted;
    rs.paused = fake_paused;
    rs.volume = fake_volume;
    *st = rs;
}
/* Lecteur du replay, réduit à l'écoute d'une radio en ligne */
bool fake_web_supported = true, fake_web_fail;
int fake_web_plays;
uint32_t fake_web_delay_ms = 3000;
static replay_status_t rp;
static uint32_t web_asked_ms;
void replay_get(replay_status_t *out)
{
    if (rp.state == REPLAY_STARTING && fake_web_delay_ms != UINT32_MAX && fake_ms - web_asked_ms >= fake_web_delay_ms)
        rp.state = REPLAY_PLAYING;
    *out = rp;
}
bool replay_active(void) { return rp.state != REPLAY_OFF; }
void replay_stop(void) { rp.state = REPLAY_OFF; }
void replay_pause(bool pause)
{
    if (rp.state != REPLAY_OFF)
        rp.state = pause ? REPLAY_PAUSED : REPLAY_PLAYING;
}
bool fake_web_active(void) { return rp.state != REPLAY_OFF && rp.live; }
/* Une émission en replay : demandée (elle s'entend après fake_web_delay_ms), puis finie */
void fake_episode(bool on)
{
    rp.live = false;
    rp.state = on ? REPLAY_STARTING : REPLAY_OFF;
    web_asked_ms = fake_ms;
}
bool webradio_supported(void) { return fake_web_supported; }
void webradio_play(const webradio_t *w)
{
    fake_web_plays++;
    rp.live = true;
    rp.web = *w;
    rp.state = fake_web_fail ? REPLAY_OFF : REPLAY_STARTING;
    if (fake_web_fail)
        rp.fail_seq++;
    web_asked_ms = fake_ms;
}
bool fake_web_playing(void)
{
    replay_status_t s;
    replay_get(&s);
    return s.state == REPLAY_PLAYING && s.live;
}
void fake_web_drop(void)
{
    rp.state = REPLAY_OFF;
    rp.fail_seq++;
}

/* Allumage et extinction en douceur (radio.c). Comme la vraie radio : une extinction en cours le reste jusqu'à
 * l'arrêt, ou jusqu'à ce qu'un ordre fasse jouer autre chose (lecture, sonnerie, montée d'un réveil, remise à
 * l'heure), qui l'annule. */
bool fake_fading;
int fake_soft_starts, fake_fade_outs, fake_stop_calls;
void radio_soft_start(uint16_t ms) { fake_soft_starts += ms != 0; }
void radio_fade_out(uint16_t ms) { fake_fading = ms != 0; fake_fade_outs += ms != 0; }

/* comme la vraie radio : jouer une station DAB+ ou éteindre arrête ce que joue le lecteur */
void radio_play(uint16_t sid) { fake_playing_sid = sid; fake_play_calls++; fake_fading = false; replay_stop(); }
void radio_stop(void) { fake_playing_sid = 0; fake_stop_calls++; fake_fading = false; replay_stop(); }
void radio_set_volume(uint8_t volume) { fake_volume = volume; }
void radio_fade_in(uint8_t volume, uint16_t seconds) { (void)seconds; fake_volume = volume; fake_fade_calls++; fake_fading = false; }
void radio_mute(bool mute) { fake_muted = mute; }
void radio_eq_update(void) {}
void radio_pause(void) {}
void radio_resume(void) {}
void radio_go_live(void) {}
void radio_seek(int32_t seconds) { (void)seconds; }
void radio_scan_start(bool reset) { (void)reset; fake_fading = false; }
void radio_scan_cancel(void) {}
uint8_t fake_tone_id;
bool fake_overlay;
void radio_tone(bool on, uint8_t tone) { fake_tone = on; fake_tone_id = tone; if (on) fake_fading = false; }
/* Sons de l'utilisateur (audio/sons.c) : ceux que la page de configuration vient de supprimer */
uint8_t fake_sons_deleted;
uint8_t sons_take_deleted(void) { uint8_t d = fake_sons_deleted; fake_sons_deleted = 0; return d; }
/* Son superposé : le dernier demandé, et jusqu'à quand il dure (0 : jusqu'à l'arrêt) */
int fake_overlay_calls;
uint8_t fake_overlay_tone, fake_overlay_volume;
static uint32_t overlay_until;
void radio_overlay(uint8_t tone, uint32_t ms, uint8_t volume)
{
    fake_overlay = ms != 0;
    if (ms) {
        fake_overlay_calls++;
        fake_overlay_tone = tone;
        fake_overlay_volume = volume;
    }
    overlay_until = ms && ms != RADIO_OVERLAY_FOREVER ? (fake_ms + ms) | 1u : 0;
}
bool radio_tone_active(void)
{
    if (fake_overlay && overlay_until && (int32_t)(fake_ms - overlay_until) >= 0)
        fake_overlay = false;       /* il a fini de lui-même */
    return fake_tone || fake_overlay;
}
void radio_sync_time(void) { fake_sync_calls++; }

/* Téléphone (bt/btctl.c) et bips de la mesure au micro (audio/audio_out.c) */
btctl_status_t fake_bt;
void btctl_get(btctl_status_t *out) { *out = fake_bt; }
uint8_t fake_bips_left;
uint8_t audio_out_bips_left(void) { return fake_bips_left; }
bool radio_get_slide(const uint16_t **p, uint16_t *w, uint16_t *h) { (void)p; (void)w; (void)h; return false; }

/* traces des fichiers de logique (stubs/log.h) : muettes dans les essais */
bool sim_verbose;
