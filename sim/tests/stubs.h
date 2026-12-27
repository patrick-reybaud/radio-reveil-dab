/* Doublures pour tester App/app sans matériel ni LVGL. */
#ifndef STUBS_H
#define STUBS_H

#include <stdbool.h>
#include <stdint.h>

#include "btctl.h"
#include "duoctl.h"
#include "radio.h"

extern int64_t fake_utc;
extern uint32_t fake_ms;
extern radio_state_t fake_radio_state;   /* état atteint après radio_play */
extern uint16_t fake_playing_sid;
extern bool fake_muted, fake_tone, fake_overlay;
extern uint8_t fake_sons_deleted;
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
/* fondus de l'allumage et de l'extinction, sons superposés, téléphone, bips de mesure */
extern bool fake_fading;
extern int fake_soft_starts, fake_fade_outs, fake_stop_calls, fake_overlay_calls;
extern uint8_t fake_overlay_tone, fake_overlay_volume, fake_bips_left;
extern btctl_status_t fake_bt;
extern duoctl_status_t fake_duo;     /* enceinte Bluetooth : reliée, et qui joue quoi */
extern bool fake_paused;             /* le direct est en pause */

/* Radio en ligne : le module est-il là, combien de fois une station a été demandée, le temps qu'elle
 * met à s'entendre (UINT32_MAX : elle se connecte sans fin), et si la demande échoue aussitôt */
extern bool fake_web_supported, fake_web_fail;
extern int fake_web_plays;
extern uint32_t fake_web_delay_ms;
bool fake_web_playing(void);                /* une radio en ligne s'entend */
bool fake_web_active(void);                 /* le lecteur a une radio en ligne en main, entendue ou non */
void fake_web_drop(void);                   /* le flux se perd en pleine écoute */
void fake_episode(bool on);                 /* une émission en replay commence, ou finit */

void fake_advance(uint32_t seconds);        /* avance le temps seconde par seconde avec app_tick */

#endif
