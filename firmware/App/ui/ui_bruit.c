/* Recherche du bruit de fond du haut-parleur : fenêtre ouverte depuis Réglages › Infos.
 *
 * Boîtier fermé, rien ne peut être mesuré : il reste l'oreille. Tant que la fenêtre est ouverte,
 * l'ampli reste allumé et ne reçoit que du silence ; on coupe alors un organe à la fois (module
 * Bluetooth et Wi-Fi, récepteur DAB), on change l'éclairage de l'écran ou la vitesse du processeur,
 * et on écoute si le bruit change. Fermer la fenêtre remet tout en marche ; seule la vitesse du
 * processeur est un réglage, gardé. Un réveil ou le minuteur qui sonne ferme la fenêtre. */
#include <stdio.h>

#include "app.h"
#include "platform.h"
#include "settings.h"
#include "ui_priv.h"

#define ROW0 84
#define ROW_H 60

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *sw_modem, *sw_dab, *sw_cpu, *btn_light[3], *lbl_cpu;
static bool dab_stopped;        /* récepteur arrêté par cette fenêtre : à relancer en la fermant */
static uint8_t light;           /* 0 = éclairage réglé, 1 = 100 %, 2 = minimum */

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    platform_noise_test(false);         /* rend le son et rallume le module */
    if (dab_stopped && app_mode() == APP_RADIO)
        app_radio_on();
    dab_stopped = false;
    light = 0;
}

bool ui_bruit_shown(void)
{
    return win != NULL;
}

static void modem_cb(lv_event_t *e)
{
    platform_noise_modem_off(!lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void dab_cb(lv_event_t *e)
{
    if (lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED)) {
        dab_stopped = false;
        if (app_mode() == APP_RADIO)
            app_radio_on();
    } else {
        dab_stopped = true;
        radio_stop();
    }
}

static void cpu_cb(lv_event_t *e)
{
    bool fast = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_get()->cpu_fast = fast;
    settings_save();
    platform_cpu_fast(fast);
}

static void light_show(void)
{
    for (int i = 0; i < 3; i++) {
        if (i == light)
            lv_obj_add_state(btn_light[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_light[i], LV_STATE_CHECKED);
    }
}

static void light_cb(lv_event_t *e)
{
    light = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    light_show();
}

static lv_obj_t *row(int n, const char *text, lv_event_cb_t cb, bool on)
{
    lv_obj_t *l = ui_label(win, text, &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, ROW0 + n * ROW_H + 8);
    if (!cb)
        return l;
    lv_obj_t *sw = lv_switch_create(win);
    ui_style_switch(sw);
    lv_obj_align(sw, LV_ALIGN_TOP_RIGHT, 0, ROW0 + n * ROW_H);
    if (on)
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return sw;
}

void ui_bruit_open(void)
{
    win = ui_modal_open("Bruit de fond du haut-parleur");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);
    dab_stopped = false;
    light = 0;

    lv_obj_t *l = ui_label(win,
                           "Le haut-parleur reste allumé et la radio se tait : il ne reste que le bruit de fond.\n"
                           "Coupez un organe à la fois et écoutez. Si le bruit change, il vient de là.",
                           &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(l, UI_CONTENT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(l, 6, 0);
    lv_obj_set_pos(l, 0, 0);

    sw_modem = row(0, LV_SYMBOL_BLUETOOTH "  Module Bluetooth et Wi-Fi", modem_cb, true);
    bool radio_on = app_mode() == APP_RADIO;
    sw_dab = row(1, radio_on ? UI_SYM_TOWER "  Récepteur de radio numérique (DAB)"
                             : UI_SYM_TOWER "  Récepteur DAB : éteint, le poste est en veille",
                 dab_cb, radio_on);
    if (!radio_on)
        lv_obj_add_state(sw_dab, LV_STATE_DISABLED);

    row(2, UI_SYM_SUN "  Éclairage de l'écran", NULL, false);
    static const char *const levels[3] = {"réglé", "100 %", "minimum"};
    for (int i = 0; i < 3; i++) {
        btn_light[i] = ui_btn(win, levels[i], &ui_font_20, light_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(btn_light[i]);
        lv_obj_set_size(btn_light[i], 124, 44);
        lv_obj_align(btn_light[i], LV_ALIGN_TOP_RIGHT, -(2 - i) * 132, ROW0 + 2 * ROW_H - 2);
    }
    light_show();

    sw_cpu = row(3, "Processeur à 400 MHz au lieu de 200", cpu_cb, settings_get()->cpu_fast != 0);
    lbl_cpu = ui_label(win, "", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(lbl_cpu, 0, ROW0 + 3 * ROW_H + 36);

    l = ui_label(win, "Fermer cette fenêtre rallume tout et rend le son. Le choix du processeur, lui, est gardé.",
                 &ui_font_16, UI_COL_DIM);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    platform_noise_test(true);
}

void ui_bruit_tick(void)
{
    if (!win)
        return;
    /* Le minuteur ou un réveil sonnent : l'essai s'arrête de lui-même (platform_noise_test) ; la
     * fenêtre, dont les interrupteurs ne diraient plus vrai, se ferme avec lui */
    if (app_timer_ringing() || app_mode() == APP_RINGING) {
        ui_modal_close();
        return;
    }
    /* l'aperçu de l'éclairage s'efface au bout de 2 s : on le renouvelle tant qu'il est choisi */
    if (light == 1)
        app_backlight_preview(100);
    else if (light == 2)
        app_backlight_preview(SETTINGS_BRIGHT_MIN);
    uint16_t mhz;
    uint8_t load;
    char buf[80];
    platform_cpu_info(&mhz, &load);
    snprintf(buf, sizeof buf, "En ce moment : %u MHz, charge %u %%.", mhz, load);
    ui_set_text(lbl_cpu, buf);
}
