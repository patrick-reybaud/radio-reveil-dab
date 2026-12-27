/* Veille : grande horloge, date et prochain réveil. Un toucher fait apparaître les menus
 * sans allumer la radio ; ils disparaissent après quelques secondes. */
#include <stdio.h>

#include "app.h"
#include "stations.h"
#include "clock.h"
#include "ui_priv.h"

#define MENU_SHOW_MS 10000

static lv_obj_t *lbl_clock, *lbl_date, *lbl_alarm, *timer_w, *bar;
static uint32_t menu_until;

static void show_menu(void)
{
    menu_until = lv_tick_get() + MENU_SHOW_MS;
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
}

static void bg_cb(lv_event_t *e)
{
    (void)e;
    show_menu();
}

static void radio_cb(lv_event_t *e)
{
    (void)e;
    /* (déjà en marche, l'heure s'éteint en fondu : un second appui ne redemande pas la station) */
    if (app_mode() != APP_RADIO)
        app_radio_on();
}

static void timer_cb(lv_event_t *e)
{
    (void)e;
    ui_timer_popup();
}

static void nav_cb(lv_event_t *e)
{
    ui_show((ui_scr_t)(uintptr_t)lv_event_get_user_data(e));
}

lv_obj_t *scr_standby_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_add_event_cb(scr, bg_cb, LV_EVENT_CLICKED, NULL);

    /* la police de l'horloge n'a que les chiffres, l'espace et « : » */
    lbl_clock = ui_label(scr, "  :  ", &ui_font_clock170, UI_COL_ACCENT);
    lv_obj_align(lbl_clock, LV_ALIGN_TOP_MID, 0, 40);
    /* Notifications dans l'espace libre entre l'heure et la date */
    ui_notif_slot(scr, scr, NULL, LV_ALIGN_TOP_MID, 0, 182, UI_W - 2 * UI_PAD);
    lbl_date = ui_label(scr, "", &ui_font_28, UI_COL_DIM);
    lv_obj_align(lbl_date, LV_ALIGN_TOP_MID, 0, 232);
    lbl_alarm = ui_label(scr, "", &ui_font_28, UI_COL_DIM);
    lv_obj_align(lbl_alarm, LV_ALIGN_TOP_MID, 0, 276);
    timer_w = ui_timer_widget(scr, &ui_font_36, 64);
    lv_obj_align(timer_w, LV_ALIGN_TOP_MID, 0, 322);

    bar = lv_obj_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, UI_W, 88);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    static const struct { const char *text; int scr; } items[] = {
        { LV_SYMBOL_POWER "  Radio", -1 },
        { UI_SYM_TIMER "  Minuteur", -2 },
        { LV_SYMBOL_LIST "  Stations", UI_SCR_STATIONS },
        { LV_SYMBOL_BELL "  Réveils", UI_SCR_ALARMS },
        { LV_SYMBOL_SETTINGS "  Réglages", UI_SCR_SETTINGS },
    };
    const int n = 5, gap = 10;
    const int w = (UI_W - 2 * UI_PAD - (n - 1) * gap) / n;
    for (int i = 0; i < n; i++) {
        lv_event_cb_t cb = items[i].scr == -1 ? radio_cb : items[i].scr == -2 ? timer_cb : nav_cb;
        lv_obj_t *b = ui_btn(bar, items[i].text, &ui_font_20, cb, (void *)(uintptr_t)items[i].scr);
        lv_obj_set_size(b, w, 64);
        lv_obj_set_pos(b, UI_PAD + i * (w + gap), 8);
    }
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    return scr;
}

void scr_standby_enter(void)
{
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
}

void scr_standby_refresh(void)
{
    char buf[64];
    struct tm t;
    clock_now(&t);
    if (clock_is_set()) {
        snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
        ui_set_text(lbl_clock, buf);
        snprintf(buf, sizeof(buf), "%s %d %s", ui_day_long[t.tm_wday], t.tm_mday, ui_month_long[t.tm_mon]);
        ui_set_text(lbl_date, buf);
    } else {
        ui_set_text(lbl_clock, "  :  ");
        ui_set_text(lbl_date, stations_count() ? "Heure inconnue : le poste la demande à la radio…"
                                               : "Heure inconnue : réglez l'heure dans les réglages");
    }
    ui_next_alarm_text(buf, sizeof(buf), true);
    ui_set_text_color(lbl_alarm, buf[0] ? UI_COL_DIM : UI_COL_FAINT);
    ui_set_text(lbl_alarm, buf[0] ? buf : UI_SYM_BELL_OFF "  Aucun réveil");

    /* largeur variable : recentrer quand elle change (pas à chaque tour, l'écran se redessinerait) */
    static int32_t timer_width;
    if (ui_timer_widget_refresh(timer_w)) {
        lv_obj_update_layout(timer_w);
        if (lv_obj_get_width(timer_w) != timer_width) {
            timer_width = lv_obj_get_width(timer_w);
            lv_obj_align(timer_w, LV_ALIGN_TOP_MID, 0, 322);
        }
    } else {
        timer_width = 0;
    }
    if (!lv_obj_has_flag(bar, LV_OBJ_FLAG_HIDDEN) && (int32_t)(lv_tick_get() - menu_until) > 0)
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
}
