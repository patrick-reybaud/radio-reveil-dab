/* Recherche des stations sur la bande III. */
#include <stdio.h>

#include "app.h"
#include "stations.h"
#include "ui_horloge.h"
#include "ui_priv.h"

static lv_obj_t *box_idle, *box_run, *lbl_intro, *bar, *lbl_chan, *lbl_found, *btn_cancel;
static bool running, seen_scanning;
static uint32_t start_tick;

static void start_cb(lv_event_t *e)
{
    bool reset = (bool)(uintptr_t)lv_event_get_user_data(e);
    radio_scan_start(reset);
    running = true;
    seen_scanning = false;
    start_tick = lv_tick_get();
    lv_obj_add_flag(box_idle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(box_run, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(btn_cancel, LV_OBJ_FLAG_HIDDEN);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_label_set_text(lbl_chan, "Démarrage du récepteur…");
    lv_label_set_text(lbl_found, "");
}

static void horloge_cb(lv_event_t *e)
{
    (void)e;
    ui_horloge_open();
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    radio_scan_cancel();
}

lv_obj_t *scr_scan_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    ui_header(scr, "Recherche des stations", UI_SCR_PREVIOUS);   /* Réglages ou Stations */

    box_idle = lv_obj_create(scr);
    lv_obj_remove_style_all(box_idle);
    lv_obj_set_size(box_idle, UI_W - 2 * UI_PAD, UI_H - UI_HEADER_H - 2 * UI_PAD);
    lv_obj_set_pos(box_idle, UI_PAD, UI_HEADER_H + UI_PAD);
    lbl_intro = ui_label(box_idle, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_intro, UI_W - 4 * UI_PAD);
    lv_obj_set_pos(lbl_intro, 8, 8);
    lv_obj_t *b = ui_btn(box_idle, UI_SYM_SEARCH "  Compléter la liste", &ui_font_28, start_cb, (void *)0);
    lv_obj_set_size(b, UI_W - 2 * UI_PAD, 84);
    lv_obj_set_pos(b, 0, 118);
    lv_obj_set_style_bg_color(b, UI_COL_ACCENT, 0);
    lv_obj_set_style_text_color(b, UI_COL_ON_ACC, 0);
    b = ui_btn(box_idle, LV_SYMBOL_REFRESH "  Repartir de zéro", &ui_font_28, start_cb, (void *)1);
    lv_obj_set_size(b, UI_W - 2 * UI_PAD, 84);
    lv_obj_set_pos(b, 0, 212);
    /* essai de réception : déplacer l'horloge des bus, qui tombe dans la bande (ui_horloge.c) */
    b = ui_btn(box_idle, "Fréquence des bus (essai de réception)…", &ui_font_20, horloge_cb, NULL);
    lv_obj_set_size(b, UI_W - 2 * UI_PAD, 56);
    lv_obj_set_pos(b, 0, 312);

    box_run = lv_obj_create(scr);
    lv_obj_remove_style_all(box_run);
    lv_obj_set_size(box_run, UI_W - 2 * UI_PAD, UI_H - UI_HEADER_H - 2 * UI_PAD);
    lv_obj_set_pos(box_run, UI_PAD, UI_HEADER_H + UI_PAD);
    lbl_chan = ui_label(box_run, "", &ui_font_28, UI_COL_TEXT);
    lv_obj_set_pos(lbl_chan, 8, 40);
    bar = lv_bar_create(box_run);
    lv_obj_set_size(bar, UI_W - 2 * UI_PAD - 16, 24);
    lv_obj_set_pos(bar, 8, 100);
    lv_obj_set_style_bg_color(bar, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, UI_COL_ACCENT, LV_PART_INDICATOR);
    lbl_found = ui_label(box_run, "", &ui_font_36, UI_COL_ACCENT);
    lv_obj_set_pos(lbl_found, 8, 160);
    btn_cancel = ui_btn(box_run, LV_SYMBOL_CLOSE "  Annuler", &ui_font_20, cancel_cb, NULL);
    lv_obj_set_size(btn_cancel, 220, 64);
    lv_obj_align(btn_cancel, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    return scr;
}

void scr_scan_enter(void)
{
    char buf[200];
    snprintf(buf, sizeof(buf),
             "La recherche balaye les 41 canaux de la bande III (5A à 13F), environ deux minutes.\n"
             "%d stations sont mémorisées. « Compléter » garde les multiplex non captés cette fois.",
             stations_count());
    lv_label_set_text(lbl_intro, buf);
    running = seen_scanning = ui_rs.state == RADIO_SCANNING;
    if (running) {
        lv_obj_add_flag(box_idle, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(box_run, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(box_idle, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(box_run, LV_OBJ_FLAG_HIDDEN);
    }
}

void scr_scan_refresh(void)
{
    const radio_status_t *r = &ui_rs;
    char buf[80];
    if (!running)
        return;
    if (r->state == RADIO_SCANNING) {
        seen_scanning = true;
        lv_bar_set_range(bar, 0, r->scan_total ? r->scan_total : 1);
        lv_bar_set_value(bar, r->scan_index, LV_ANIM_OFF);
        snprintf(buf, sizeof(buf), "Canal %s  (%u / %u)", r->channel[0] ? r->channel : "…",
                 (unsigned)r->scan_index + 1, (unsigned)r->scan_total);
        ui_set_text(lbl_chan, buf);
        snprintf(buf, sizeof(buf), "%u services trouvés", (unsigned)r->scan_found);
        ui_set_text(lbl_found, buf);
    } else if (seen_scanning || r->state == RADIO_ERROR || lv_tick_elaps(start_tick) > 40000) {
        /* Terminé, annulé ou impossible (récepteur absent) */
        running = false;
        lv_bar_set_value(bar, lv_bar_get_max_value(bar), LV_ANIM_OFF);
        if (seen_scanning && r->scan_kept)
            snprintf(buf, sizeof(buf), "Rien capté : les %d stations connues sont gardées", stations_count());
        else if (seen_scanning)
            snprintf(buf, sizeof(buf), "Terminé : %d station%s", stations_count(), stations_count() > 1 ? "s" : "");
        else
            snprintf(buf, sizeof(buf), "Échec : %s", ui_state_text(r->state));
        ui_set_text(lbl_chan, buf);
        lv_obj_add_flag(btn_cancel, LV_OBJ_FLAG_HIDDEN);
        /* la reprise de l'écoute est faite par ui_tick(), même si l'on a quitté cet écran */
        if (!seen_scanning && app_mode() == APP_RADIO)
            app_radio_on();
    }
}
