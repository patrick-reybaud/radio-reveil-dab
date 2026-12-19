#include "stubs.h"

#include <string.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "storage_backend.h"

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
static uint8_t store[3][32768 + 64];
static size_t store_len[3];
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
    rs.volume = fake_volume;
    *st = rs;
}
void radio_play(uint16_t sid) { fake_playing_sid = sid; fake_play_calls++; }
void radio_stop(void) { fake_playing_sid = 0; }
void radio_set_volume(uint8_t volume) { fake_volume = volume; }
void radio_fade_in(uint8_t volume, uint16_t seconds) { (void)seconds; fake_volume = volume; fake_fade_calls++; }
void radio_mute(bool mute) { fake_muted = mute; }
void radio_eq_update(void) {}
void radio_pause(void) {}
void radio_resume(void) {}
void radio_go_live(void) {}
void radio_seek(int32_t seconds) { (void)seconds; }
void radio_scan_start(bool reset) { (void)reset; }
void radio_scan_cancel(void) {}
uint8_t fake_tone_id;
bool fake_overlay;
void radio_tone(bool on, uint8_t tone) { fake_tone = on; fake_tone_id = tone; }
void radio_overlay(uint8_t tone, uint32_t ms, uint8_t volume) { (void)tone; (void)volume; fake_overlay = ms != 0; }
void radio_sync_time(void) { fake_sync_calls++; }
bool radio_get_slide(const uint16_t **p, uint16_t *w, uint16_t *h) { (void)p; (void)w; (void)h; return false; }
