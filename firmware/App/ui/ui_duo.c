/* Poste et enceinte ensemble : fenêtre ouverte depuis Réglages › Bluetooth. Ce que fait le
 * haut-parleur du poste quand une enceinte joue (il se tait, il joue aussi, ou chacun sa voie), et
 * le retard qui le fait tomber avec l'enceinte (duo.h). Chaque geste s'entend aussitôt et
 * s'enregistre : btctl_tick() relit les réglages à chaque tour. */
#include <stdio.h>

#include "duo.h"
#include "settings.h"
#include "ui_priv.h"

#define GAP 12
#define BTN_W ((UI_CONTENT_W - GAP) / 2)
#define BTN_H 54
#define HINT_Y (2 * (BTN_H + GAP) + 2)
#define DELAY_Y 190
#define STEP_W 72
#define STEP_H 48

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *btn_mode[DUO_MODES], *lbl_hint, *lbl_delay, *sl_delay, *btn_less, *btn_more, *lbl_how;

static const char *const mode_name[DUO_MODES] = {
    "Le poste se tait", "Le poste joue aussi", "Stéréo : poste à gauche", "Stéréo : poste à droite"};
static const char *const mode_hint[DUO_MODES] = {
    "Seule l'enceinte joue. Les réveils sonnent toujours dans le poste.",
    "Le poste et l'enceinte jouent la même chose.",
    "Le poste joue la voie gauche, l'enceinte la voie droite : placez l'enceinte à droite du poste.",
    "Le poste joue la voie droite, l'enceinte la voie gauche : placez l'enceinte à gauche du poste."};

const char *ui_duo_label(void)
{
    static const char *const names[DUO_MODES] = {"se tait", "joue aussi", "stéréo, à gauche", "stéréo, à droite"};
    uint8_t m = settings_get()->spk_duo;
    return names[m < DUO_MODES ? m : 0];
}

static void redraw(void)
{
    const settings_t *s = settings_get();
    uint8_t m = s->spk_duo < DUO_MODES ? s->spk_duo : DUO_OFF;
    char buf[48];
    for (int i = 0; i < DUO_MODES; i++) {
        if (i == m)
            lv_obj_add_state(btn_mode[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_mode[i], LV_STATE_CHECKED);
    }
    ui_set_text(lbl_hint, mode_hint[m]);
    unsigned ms = duo_delay_ms(s->spk_delay);
    snprintf(buf, sizeof buf, "Retard du poste : %u ms", ms);
    ui_set_text(lbl_delay, buf);
    if (lv_slider_get_value(sl_delay) != (int32_t)(ms / DUO_DELAY_STEP_MS))
        lv_slider_set_value(sl_delay, (int32_t)(ms / DUO_DELAY_STEP_MS), LV_ANIM_OFF);
    /* Sans objet tant que le poste se tait : le retard sert aussi aux réveils, mais ne se règle
     * qu'à l'oreille, les deux en marche */
    bool off = m == DUO_OFF;
    lv_obj_t *const dim[] = {lbl_delay, sl_delay, btn_less, btn_more, lbl_how};
    for (unsigned i = 0; i < sizeof dim / sizeof dim[0]; i++) {
        lv_obj_set_style_opa(dim[i], off ? LV_OPA_40 : LV_OPA_COVER, 0);
        if (off && dim[i] != lbl_delay && dim[i] != lbl_how)
            lv_obj_add_state(dim[i], LV_STATE_DISABLED);
        else
            lv_obj_remove_state(dim[i], LV_STATE_DISABLED);
    }
}

static void set_delay(int32_t ms)
{
    if (ms < 0)
        ms = 0;
    if (ms > (int32_t)DUO_DELAY_MAX_MS)
        ms = (int32_t)DUO_DELAY_MAX_MS;
    settings_get()->spk_delay = duo_delay_store((uint16_t)ms);
    settings_save();
    redraw();
}

static void mode_cb(lv_event_t *e)
{
    settings_get()->spk_duo = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    settings_save();
    redraw();
}

static void slider_cb(lv_event_t *e)
{
    set_delay(lv_slider_get_value(lv_event_get_target_obj(e)) * (int32_t)DUO_DELAY_STEP_MS);
}

static void step_cb(lv_event_t *e)
{
    int32_t d = (int32_t)(intptr_t)lv_event_get_user_data(e);
    set_delay((int32_t)duo_delay_ms(settings_get()->spk_delay) + d * (int32_t)DUO_DELAY_STEP_MS);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == win)
        win = NULL;
}

void ui_duo_open(void)
{
    win = ui_modal_open("Poste et enceinte");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    for (int i = 0; i < DUO_MODES; i++) {
        lv_obj_t *b = ui_btn(win, mode_name[i], &ui_font_20, mode_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(b);
        lv_obj_set_size(b, BTN_W, BTN_H);
        lv_obj_set_pos(b, (i % 2) * (BTN_W + GAP), (i / 2) * (BTN_H + GAP));
        btn_mode[i] = b;
    }
    lbl_hint = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_hint, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_hint, 0, HINT_Y);

    lbl_delay = ui_label(win, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(lbl_delay, 0, DELAY_Y + 12);
    btn_less = ui_btn(win, LV_SYMBOL_MINUS, &ui_font_20, step_cb, (void *)(intptr_t)-1);
    lv_obj_set_size(btn_less, STEP_W, STEP_H);
    lv_obj_set_pos(btn_less, UI_CONTENT_W - 2 * STEP_W - GAP, DELAY_Y);
    btn_more = ui_btn(win, LV_SYMBOL_PLUS, &ui_font_20, step_cb, (void *)(intptr_t)1);
    lv_obj_set_size(btn_more, STEP_W, STEP_H);
    lv_obj_set_pos(btn_more, UI_CONTENT_W - STEP_W, DELAY_Y);

    sl_delay = lv_slider_create(win);
    ui_style_slider(sl_delay);
    lv_slider_set_range(sl_delay, 0, (int32_t)(DUO_DELAY_MAX_MS / DUO_DELAY_STEP_MS));
    lv_obj_set_size(sl_delay, UI_CONTENT_W - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(sl_delay, UI_SLIDER_MARGIN, DELAY_Y + STEP_H + 28);
    lv_obj_add_event_cb(sl_delay, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lbl_how = ui_label(win, "L'enceinte joue un peu après le poste. Écoutez une voix, enceinte en marche, et déplacez "
                            "le curseur jusqu'à ne plus entendre d'écho : + et - pour finir, par pas de 5 ms. "
                            "Chaque enceinte a son retard.",
                       &ui_font_16, UI_COL_FAINT);
    lv_obj_set_width(lbl_how, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_how, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_how, 0, DELAY_Y + STEP_H + 64);
    redraw();
}

bool ui_duo_shown(void)
{
    return win != NULL;
}
