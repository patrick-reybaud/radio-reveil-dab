/* Doublures pour tester App/app sans matériel ni LVGL. */
#ifndef STUBS_H
#define STUBS_H

#include <stdbool.h>
#include <stdint.h>

#include "radio.h"

extern int64_t fake_utc;
extern uint32_t fake_ms;
extern radio_state_t fake_radio_state;   /* état atteint après radio_play */
extern uint16_t fake_playing_sid;
extern bool fake_muted, fake_tone, fake_overlay;
extern uint8_t fake_tone_id;
extern int fake_fade_calls, fake_play_calls, fake_low_power_calls;
extern int fake_low_power_level;     /* dernier niveau demandé (platform_lp_t) */
extern int fake_backlight;           /* dernier éclairage demandé (%) */
extern uint8_t fake_volume;
extern int64_t fake_wakeup;
extern int64_t fake_alarm_mark;      /* ce que la plateforme garde d'un redémarrage à l'autre */
extern bool fake_clock_set;
extern int64_t fake_dab_sync;
extern int fake_sync_calls;

void fake_advance(uint32_t seconds);        /* avance le temps seconde par seconde avec app_tick */

#endif
