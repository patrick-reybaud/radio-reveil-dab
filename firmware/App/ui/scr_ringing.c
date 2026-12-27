/* Sonnerie : tout l'écran est le bouton SNOOZE, ARRÊTER en bas. */
#include <stdio.h>

#include "app.h"
#include "clock.h"
#include "settings.h"
#include "sons.h"
#include "stations.h"
#include "tones.h"
#include "ui_priv.h"

#define STOP_H 104

static lv_obj_t *lbl_clock, *lbl_info, *lbl_snooze;

/* L'écran reste un instant après le rappel ou l'arrêt, le temps de s'éteindre en fondu (app_view_mode) : un
 * second appui qui tombe dessus ne fait plus rien. Sans cela « Arrêter » après « Rappel » perdrait le rappel. */
static void snooze_cb(lv_event_t *e)
{
    (void)e;
    if (app_mode() == APP_RINGING)
        app_snooze();
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    if (app_mode() == APP_RINGING)
        app_alarm_stop();
}

lv_obj_t *scr_ringing_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);

    lv_obj_t *snooze = ui_btn(scr, NULL, NULL, snooze_cb, NULL);
    lv_obj_set_size(snooze, UI_W - 2 * UI_PAD, UI_H - STOP_H - 3 * UI_PAD);
    lv_obj_set_pos(snooze, UI_PAD, UI_PAD);
    lv_obj_set_style_radius(snooze, 24, 0);
    lv_obj_set_style_bg_color(snooze, lv_color_hex(0x1A1608), 0);
    lv_obj_set_style_border_color(snooze, UI_COL_ACCENT, 0);
    lv_obj_set_style_border_width(snooze, 2, 0);

    lbl_clock = ui_label(snooze, "", &ui_font_clock170, UI_COL_ACCENT);
    lv_obj_align(lbl_clock, LV_ALIGN_TOP_MID, 0, 26);
    lbl_snooze = ui_label(snooze, UI_SYM_MOON "  SNOOZE", &ui_font_36, UI_COL_TEXT);
    lv_obj_align(lbl_snooze, LV_ALIGN_TOP_MID, 0, 214);
    lbl_info = ui_label(snooze, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_info, UI_W - 80);
    lv_label_set_long_mode(lbl_info, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(lbl_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lbl_info, LV_ALIGN_TOP_MID, 0, 264);

    lv_obj_t *stop = ui_btn(scr, LV_SYMBOL_STOP "   ARRÊTER", &ui_font_36, stop_cb, NULL);
    lv_obj_set_size(stop, UI_W - 2 * UI_PAD, STOP_H);
    lv_obj_align(stop, LV_ALIGN_BOTTOM_MID, 0, -UI_PAD);
    lv_obj_set_style_radius(stop, 24, 0);
    lv_obj_set_style_bg_color(stop, lv_color_hex(0x3A1716), 0);
    lv_obj_set_style_text_color(stop, lv_color_hex(0xFFB4AE), 0);
    return scr;
}

void scr_ringing_refresh(void)
{
    char buf[96];
    struct tm t;
    clock_now(&t);
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    ui_set_text(lbl_clock, buf);

    int idx = app_ringing_alarm();
    if (idx < 0)
        return;
    const alarm_t *a = &settings_get()->alarms[idx];
    const char *src;
    if (a->source == ALARM_SRC_WEB && !app_ringing_tone() && ui_rp.live && ui_rp.state != REPLAY_OFF)
        /* radio en ligne : son nom dès qu'on l'entend ; avant, elle se connecte */
        src = ui_rp.state == REPLAY_PLAYING ? ui_rp.item.show : "connexion à la radio en ligne…";
    else if (a->source == ALARM_SRC_WEB)
        src = app_ringing_tone() ? ring_name(a->tone) : "connexion à la radio en ligne…";
    else if (ui_rs.state == RADIO_PLAYING && ui_rs.sid)
        src = ui_rs.label;
    else if (a->source == ALARM_SRC_TONE || ui_rs.state == RADIO_OFF)
        src = ring_name(a->tone);
    else
        src = ui_state_text(ui_rs.state);
    snprintf(buf, sizeof(buf), "Réveil %d  ·  %s  ·  snooze %d min", idx + 1, src, a->snooze_min);
    ui_set_text(lbl_info, buf);
}
