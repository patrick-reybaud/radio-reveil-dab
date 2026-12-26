/* Réglages : heure, affichage, son, stations, Bluetooth, Wi-Fi et diagnostic. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "eq.h"
#include "platform.h"
#include "settings.h"
#include "sons.h"
#include "stations.h"
#include "tones.h"
#include "ui_priv.h"

#define TAB_W 180
#define CONTENT_W (UI_W - TAB_W)
#define ROW_W (CONTENT_W - 2 * 24)

static lv_obj_t *tabview;

/* Heure */
static lv_obj_t *sw_auto, *lbl_sync, *roll_d, *roll_mo, *roll_y, *roll_hh, *roll_mi, *btn_set;
/* Affichage */
static lv_obj_t *sl_day, *sl_night, *lbl_day, *lbl_night, *lbl_nfrom, *lbl_nto, *btn_mode[2];
static lv_obj_t *sw_touch, *lbl_touch;
/* Son */
static lv_obj_t *sl_vmax, *lbl_vmax, *lbl_cut, *sw_click, *dd_ttone, *lbl_eq;
/* Stations */
static lv_obj_t *lbl_count;
/* Diagnostic */
static lv_obj_t *lbl_diag_k, *lbl_diag_v, *lbl_maj;

#define YEAR_MIN 2024

static lv_obj_t *section(lv_obj_t *tab, const char *text, int y)
{
    lv_obj_t *l = ui_label(tab, text, &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 0, y);
    return l;
}

static lv_obj_t *roller(lv_obj_t *parent, const char *opts, int w)
{
    lv_obj_t *r = lv_roller_create(parent);
    lv_roller_set_options(r, opts, LV_ROLLER_MODE_NORMAL);
    ui_style_roller(r, &ui_font_20);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, w);
    return r;
}

/* --- Heure --------------------------------------------------------------- */

static void time_form_load(void)
{
    struct tm t;
    clock_now(&t);
    int y = t.tm_year + 1900 - YEAR_MIN;
    lv_roller_set_selected(roll_d, (uint32_t)t.tm_mday - 1, LV_ANIM_OFF);
    lv_roller_set_selected(roll_mo, (uint32_t)t.tm_mon, LV_ANIM_OFF);
    lv_roller_set_selected(roll_y, (uint32_t)(y < 0 ? 0 : y), LV_ANIM_OFF);
    lv_roller_set_selected(roll_hh, (uint32_t)t.tm_hour, LV_ANIM_OFF);
    lv_roller_set_selected(roll_mi, (uint32_t)t.tm_min, LV_ANIM_OFF);
}

static void auto_cb(lv_event_t *e)
{
    settings_get()->auto_time = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
}

static void set_time_cb(lv_event_t *e)
{
    (void)e;
    struct tm t = { 0 };
    t.tm_mday = (int)lv_roller_get_selected(roll_d) + 1;
    t.tm_mon = (int)lv_roller_get_selected(roll_mo);
    t.tm_year = (int)lv_roller_get_selected(roll_y) + YEAR_MIN - 1900;
    t.tm_hour = (int)lv_roller_get_selected(roll_hh);
    t.tm_min = (int)lv_roller_get_selected(roll_mi);
    clock_set_local(&t);
    settings_get()->auto_time = false;      /* sinon le DAB la remplacerait */
    settings_save();
    lv_obj_remove_state(sw_auto, LV_STATE_CHECKED);
    ui_toast("Heure réglée");
}

static void build_time(lv_obj_t *tab)
{
    lv_obj_t *l = ui_label(tab, "Heure automatique (DAB)", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 8);
    sw_auto = lv_switch_create(tab);
    ui_style_switch(sw_auto);
    lv_obj_align(sw_auto, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_add_event_cb(sw_auto, auto_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lbl_sync = ui_label(tab, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(lbl_sync, 0, 42);

    section(tab, "Réglage manuel", 92);
    static char days[31 * 3], months[12 * 7], years[17 * 5], hours[24 * 3], mins[60 * 3];
    days[0] = months[0] = years[0] = hours[0] = mins[0] = 0;
    for (int i = 0; i < 60; i++) {
        char t[8];
        snprintf(t, sizeof(t), i ? "\n%02d" : "%02d", i);
        if (i < 24)
            strcat(hours, t);
        strcat(mins, t);
        if (i < 31) {
            snprintf(t, sizeof(t), i ? "\n%d" : "%d", i + 1);
            strcat(days, t);
        }
        if (i < 12) {
            strcat(months, i ? "\n" : "");
            strcat(months, ui_month_short[i]);
        }
        if (i < 17) {
            snprintf(t, sizeof(t), i ? "\n%d" : "%d", YEAR_MIN + i);
            strcat(years, t);
        }
    }
    roll_d = roller(tab, days, 70);
    lv_obj_set_pos(roll_d, 0, 120);
    roll_mo = roller(tab, months, 100);
    lv_obj_set_pos(roll_mo, 78, 120);
    roll_y = roller(tab, years, 90);
    lv_obj_set_pos(roll_y, 186, 120);
    roll_hh = roller(tab, hours, 70);
    lv_obj_set_pos(roll_hh, 312, 120);
    lv_obj_t *c = ui_label(tab, ":", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_pos(c, 388, 150);
    roll_mi = roller(tab, mins, 70);
    lv_obj_set_pos(roll_mi, 404, 120);
    btn_set = ui_btn(tab, "Régler l'heure", &ui_font_20, set_time_cb, NULL);
    lv_obj_set_size(btn_set, 220, 52);
    lv_obj_set_pos(btn_set, 0, 270);
    l = ui_label(tab, "Le réglage manuel désactive l'heure automatique.", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 336);
}

/* --- Affichage ----------------------------------------------------------- */

static void display_values(void)
{
    settings_t *s = settings_get();
    char buf[48];
    snprintf(buf, sizeof(buf), UI_SYM_SUN "  Luminosité de jour  %d %%", s->bright_day);
    lv_label_set_text(lbl_day, buf);
    snprintf(buf, sizeof(buf), UI_SYM_MOON "  Luminosité de nuit  %d %%", s->bright_night);
    lv_label_set_text(lbl_night, buf);
    snprintf(buf, sizeof(buf), "%d h", s->night_from);
    lv_label_set_text(lbl_nfrom, buf);
    snprintf(buf, sizeof(buf), "%d h", s->night_to);
    lv_label_set_text(lbl_nto, buf);
    for (int i = 0; i < 2; i++) {
        if (s->standby_mode == i)
            lv_obj_add_state(btn_mode[i], LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_mode[i], LV_STATE_CHECKED);
    }
    /* « un toucher montre l'heure » n'a de sens que si l'écran s'éteint */
    bool dark = s->standby_mode == STANDBY_DEEP;
    if (dark)
        lv_obj_remove_state(sw_touch, LV_STATE_DISABLED);
    else
        lv_obj_add_state(sw_touch, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(lbl_touch, dark ? UI_COL_TEXT : UI_COL_FAINT, 0);
    if (s->standby_touch)
        lv_obj_add_state(sw_touch, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(sw_touch, LV_STATE_CHECKED);
}

static void bright_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target_obj(e);
    uint8_t v = (uint8_t)lv_slider_get_value(sl);
    if (sl == sl_day)
        settings_get()->bright_day = v;
    else
        settings_get()->bright_night = v;
    app_backlight_preview(v);   /* aperçu ; l'éclairage normal revient 2 s après le dernier geste */
    settings_save();
    display_values();
}

static void hour_step_cb(lv_event_t *e)
{
    int code = (int)(uintptr_t)lv_event_get_user_data(e);    /* 0/1 = début -/+, 2/3 = fin -/+ */
    settings_t *s = settings_get();
    uint8_t *h = code < 2 ? &s->night_from : &s->night_to;
    *h = (uint8_t)((*h + (code & 1 ? 1 : 23)) % 24);
    settings_save();
    display_values();
}

static void mode_cb(lv_event_t *e)
{
    settings_get()->standby_mode = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    settings_save();
    display_values();
}

static void touch_cb(lv_event_t *e)
{
    settings_get()->standby_touch = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
}

static lv_obj_t *stepper(lv_obj_t *tab, int x, int y, int code)
{
    lv_obj_t *m = ui_btn(tab, LV_SYMBOL_MINUS, &ui_font_20, hour_step_cb, (void *)(uintptr_t)code);
    lv_obj_set_size(m, 52, 48);
    lv_obj_set_pos(m, x, y);
    lv_obj_t *l = ui_label(tab, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(l, 64);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, x + 52, y + 12);
    lv_obj_t *p = ui_btn(tab, LV_SYMBOL_PLUS, &ui_font_20, hour_step_cb, (void *)(uintptr_t)(code + 1));
    lv_obj_set_size(p, 52, 48);
    lv_obj_set_pos(p, x + 116, y);
    return l;
}

static lv_obj_t *slider_row(lv_obj_t *tab, int y, lv_obj_t **label, int min, int max, lv_event_cb_t cb)
{
    *label = ui_label(tab, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(*label, 0, y);
    lv_obj_t *s = lv_slider_create(tab);
    ui_style_slider(s);
    lv_slider_set_range(s, min, max);
    lv_obj_set_size(s, ROW_W - 2 * UI_SLIDER_MARGIN, 12);
    lv_obj_set_pos(s, UI_SLIDER_MARGIN, y + 40);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return s;
}

static void build_display(lv_obj_t *tab)
{
    sl_day = slider_row(tab, 0, &lbl_day, SETTINGS_BRIGHT_MIN, 100, bright_cb);
    sl_night = slider_row(tab, 66, &lbl_night, SETTINGS_BRIGHT_MIN, 100, bright_cb);

    lv_obj_t *l = ui_label(tab, "Nuit de", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 142);
    lbl_nfrom = stepper(tab, 90, 130, 0);
    l = ui_label(tab, "à", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 274, 142);
    lbl_nto = stepper(tab, 300, 130, 2);

    /* Ce que fait l'écran quand on éteint la radio. « s'éteint » : aussitôt, et le bouton rallume
     * la radio ; avec l'option, un toucher montre l'heure quelques secondes. */
    section(tab, "Radio éteinte, l'écran", 192);
    static const char *const modes[2] = { UI_SYM_CLOCK "  affiche l'heure", LV_SYMBOL_POWER "  s'éteint" };
    for (int i = 0; i < 2; i++) {
        btn_mode[i] = ui_btn(tab, modes[i], &ui_font_20, mode_cb, (void *)(uintptr_t)i);
        ui_btn_set_checked_style(btn_mode[i]);
        lv_obj_set_size(btn_mode[i], (ROW_W - 12) / 2, 48);
        lv_obj_set_pos(btn_mode[i], i * ((ROW_W - 12) / 2 + 12), 218);
    }
    lbl_touch = ui_label(tab, "Écran éteint : un toucher montre l'heure", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(lbl_touch, 0, 288);
    sw_touch = lv_switch_create(tab);
    ui_style_switch(sw_touch);
    lv_obj_align(sw_touch, LV_ALIGN_TOP_RIGHT, 0, 280);
    lv_obj_add_event_cb(sw_touch, touch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    l = ui_label(tab, "Appui long sur le bouton : arrêt complet, seul le bouton relance le poste.", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 338);
}

/* --- Son ----------------------------------------------------------------- */

static void cut_show(void);

static void vmax_cb(lv_event_t *e)
{
    settings_t *s = settings_get();
    s->volume_max = (uint8_t)lv_slider_get_value(lv_event_get_target_obj(e));
    /* le volume en cours rentre sous la limite, et reste du bon côté du seuil de coupure de l'ampli,
     * qui ne dépasse jamais cette limite */
    app_set_volume(s->volume);
    cut_show();
    char buf[40];
    snprintf(buf, sizeof(buf), "Volume maximal  %d", s->volume_max);
    lv_label_set_text(lbl_vmax, buf);
}

/* Seuil sous lequel l'ampli du haut-parleur est coupé : « jamais », puis 1 (à zéro seulement) à
 * SETTINGS_AMP_CUT_MAX, de 1 en 1 jusqu'à 10 et de 5 en 5 ensuite */
/* Le seuil affiché est celui qui s'applique : il ne dépasse jamais le volume maximal */
static void cut_show(void)
{
    const settings_t *s = settings_get();
    char buf[12];
    if (s->amp_cut == SETTINGS_AMP_CUT_NEVER)
        snprintf(buf, sizeof buf, "jamais");
    else
        snprintf(buf, sizeof buf, "%d", settings_volume_floor(s));
    ui_set_text(lbl_cut, buf);
}

/* Volume d'écoute avant qu'on touche au seuil, et celui que le seuil lui a imposé : monter le seuil
 * au-dessus du volume en cours coupe le son, le redescendre le rend tel qu'il était */
static uint8_t cut_ref, cut_set;

static void cut_cb(lv_event_t *e)
{
    settings_t *s = settings_get();
    bool up = lv_event_get_user_data(e) != NULL;
    if (s->volume != cut_set)
        cut_ref = s->volume;        /* réglé ailleurs entre-temps (joystick) */
    int v = settings_volume_floor(s);   /* 0 : jamais */
    if (up)
        v = v < 10 ? v + 1 : (v / 5 + 1) * 5;
    else
        v = v <= 10 ? v - 1 : (v - 1) / 5 * 5;
    int max = s->volume_max < SETTINGS_AMP_CUT_MAX ? s->volume_max : SETTINGS_AMP_CUT_MAX;
    v = v < 0 ? 0 : v > max ? max : v;
    s->amp_cut = v ? (uint8_t)v : SETTINGS_AMP_CUT_NEVER;
    app_set_volume(cut_ref < v ? 0 : cut_ref);
    cut_set = s->volume;
    cut_show();
}

static void click_cb(lv_event_t *e)
{
    settings_get()->key_click_off = !lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
}

static void ttone_cb(lv_event_t *e)
{
    settings_get()->timer_tone = ring_id_at((int)lv_dropdown_get_selected(lv_event_get_target_obj(e)));
    settings_save();
}

/* Liste des sonneries du minuteur : refaite quand un fichier de l'utilisateur arrive ou s'en va */
static uint32_t ttone_gen = UINT32_MAX;
static void ttone_fill(void)
{
    static char opts[TONE_COUNT * 24 + SONS_MAX * (SON_NAME_MAX + 8)];
    if (ttone_gen != sons_generation() && !lv_dropdown_is_open(dd_ttone)) {
        ttone_gen = sons_generation();
        ui_ring_options(opts, sizeof opts);
        lv_dropdown_set_options(dd_ttone, opts);
        lv_dropdown_set_selected(dd_ttone, (uint32_t)ring_index_of(settings_get()->timer_tone));
    }
}

static void ttone_listen_cb(lv_event_t *e)
{
    (void)e;
    const settings_t *s = settings_get();
    radio_overlay(s->timer_tone, 6000, s->volume < 50 ? 50 : s->volume);
}

static void eq_cb(lv_event_t *e)
{
    (void)e;
    ui_eq_open();
}

static void build_sound(lv_obj_t *tab)
{
    sl_vmax = slider_row(tab, 0, &lbl_vmax, SETTINGS_VOLUME_MAX_MIN, 100, vmax_cb);
    lv_obj_t *l = ui_label(tab, "Limite le volume d'écoute. Celui de chaque réveil se règle dans Réveils.",
                           &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 64);

    /* Ampli coupé à bas volume : − seuil + */
    l = ui_label(tab, "Ampli coupé sous le volume", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 108);
    lv_obj_t *b = ui_btn(tab, LV_SYMBOL_MINUS, &ui_font_20, cut_cb, NULL);
    lv_obj_set_size(b, 52, 48);
    lv_obj_set_pos(b, ROW_W - 188, 96);
    lbl_cut = ui_label(tab, "", &ui_font_20, UI_COL_ACCENT);
    lv_obj_set_width(lbl_cut, 84);
    lv_obj_set_style_text_align(lbl_cut, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(lbl_cut, ROW_W - 136, 108);
    b = ui_btn(tab, LV_SYMBOL_PLUS, &ui_font_20, cut_cb, (void *)(uintptr_t)1);
    lv_obj_set_size(b, 52, 48);
    lv_obj_set_pos(b, ROW_W - 52, 96);
    l = ui_label(tab, "En dessous, le son se coupe et l'ampli s'éteint : plus de souffle.", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 150);

    /* Égaliseur : le bouton ouvre sa fenêtre et rappelle le préréglage en cours */
    b = ui_btn(tab, "", &ui_font_20, eq_cb, NULL);
    lv_obj_set_size(b, ROW_W, 52);
    lv_obj_set_pos(b, 0, 182);
    lbl_eq = lv_obj_get_child(b, 0);

    l = ui_label(tab, "Son des touches", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 254);
    sw_click = lv_switch_create(tab);
    ui_style_switch(sw_click);
    lv_obj_align(sw_click, LV_ALIGN_TOP_RIGHT, 0, 246);
    lv_obj_add_event_cb(sw_click, click_cb, LV_EVENT_VALUE_CHANGED, NULL);

    l = ui_label(tab, "Sonnerie du minuteur", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, 312);
    /* Ses lignes sont posées à l'entrée dans l'écran (ttone_fill) : choisir une ligne ici ferait
     * calculer la mise en page avec trois onglets seulement, et LVGL 9.2 garderait leur hauteur */
    dd_ttone = lv_dropdown_create(tab);
    ui_style_dropdown(dd_ttone);
    lv_obj_set_size(dd_ttone, 240, 52);
    lv_obj_align(dd_ttone, LV_ALIGN_TOP_RIGHT, -66, 298);
    lv_obj_add_event_cb(dd_ttone, ttone_cb, LV_EVENT_VALUE_CHANGED, NULL);
    b = ui_btn(tab, LV_SYMBOL_PLAY, &ui_font_20, ttone_listen_cb, NULL);
    lv_obj_set_size(b, 56, 52);
    lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 0, 298);
}

/* Libellé du bouton de l'égaliseur : préréglage, et les réglages qui s'en écartent */
static void eq_summary(void)
{
    const settings_t *s = settings_get();
    char buf[96], extra[48] = "";
    if (s->eq_bass)
        snprintf(extra, sizeof extra, "  ·  graves %+d", s->eq_bass);
    if (s->eq_treble)
        snprintf(extra + strlen(extra), sizeof extra - strlen(extra), "  ·  aigus %+d", s->eq_treble);
    snprintf(buf, sizeof buf, UI_SYM_MUSIC "  Égaliseur : %s%s", eq_preset_name(s->eq_preset), extra);
    ui_set_text(lbl_eq, buf);
}

/* --- Stations ------------------------------------------------------------ */

static void scan_cb(lv_event_t *e)
{
    (void)e;
    ui_show(UI_SCR_SCAN);
}

static void clear_presets_cb(lv_event_t *e)
{
    (void)e;
    app_presets_clear();        /* stations DAB+ et radios en ligne */
    ui_toast("Présélections effacées");
}

static void build_stations(lv_obj_t *tab)
{
    lbl_count = ui_label(tab, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(lbl_count, 0, 8);
    lv_obj_t *b = ui_btn(tab, UI_SYM_SEARCH "  Rechercher les stations", &ui_font_20, scan_cb, NULL);
    lv_obj_set_size(b, ROW_W, 64);
    lv_obj_set_pos(b, 0, 56);
    b = ui_btn(tab, LV_SYMBOL_TRASH "  Effacer les présélections", &ui_font_20, clear_presets_cb, NULL);
    lv_obj_set_size(b, ROW_W, 64);
    lv_obj_set_pos(b, 0, 136);
    lv_obj_t *l = ui_label(tab, "Pour mémoriser une présélection : appui long sur une touche\n"
                                "de l'écran radio, ou sur une station de la liste.",
                           &ui_font_16, UI_COL_FAINT);
    lv_obj_set_pos(l, 0, 222);
}

/* --- Diagnostic ---------------------------------------------------------- */

static void maj_cb(lv_event_t *e)
{
    (void)e;
    ui_github_open();
}

static void bug_cb(lv_event_t *e)
{
    (void)e;
    ui_bug_start();
}

#define BUG_W 236            /* largeur du bouton « Déclarer un bug » */

static void build_info(lv_obj_t *tab)
{
    lbl_diag_k = ui_label(tab, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(lbl_diag_k, 0, 0);
    lv_obj_set_style_text_line_space(lbl_diag_k, 5, 0);
    lbl_diag_v = ui_label(tab, "", &ui_font_16, UI_COL_TEXT);
    lv_obj_set_pos(lbl_diag_v, 190, 0);
    lv_obj_set_width(lbl_diag_v, ROW_W - 190);
    lv_obj_set_style_text_line_space(lbl_diag_v, 5, 0);
    lv_label_set_text(lbl_diag_k, "État\nStation\nFormat\nSignal\nAU décodées\nAU en erreur\n"
                                  "Reed-Solomon\nPertes de synchro\nRécepteur\nLogiciel\nProcesseur\nHeure");
    /* Deux boutons en bas : les mises à jour, dont le libellé annonce une nouvelle version, et la
     * déclaration d'un bug */
    lv_obj_t *b = ui_btn(tab, "", &ui_font_20, maj_cb, NULL);
    lbl_maj = lv_obj_get_child(b, 0);
    lv_obj_set_size(b, ROW_W - BUG_W - 12, 52);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    b = ui_btn(tab, LV_SYMBOL_WARNING "  Déclarer un bug", &ui_font_20, bug_cb, NULL);
    lv_obj_set_size(b, BUG_W, 52);
    lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

static void refresh_info(void)
{
    const radio_status_t *r = &ui_rs;
    char sync[40] = "jamais réglée par le DAB";
    int64_t last = clock_last_dab_sync();
    if (last) {
        struct tm t;
        clock_local(last, &t);
        snprintf(sync, sizeof(sync), "DAB, %02d/%02d %02d:%02d", t.tm_mday, t.tm_mon + 1, t.tm_hour, t.tm_min);
    } else if (clock_is_set()) {
        snprintf(sync, sizeof(sync), "réglée à la main");
    }
    static char buf[512];       /* hors de la pile de la tâche principale */
    uint16_t mhz;
    uint8_t load;
    platform_cpu_info(&mhz, &load);
    /* fréquence du cœur, celle des bus (c'est elle qu'on règle pour la réception, ui_horloge.c), puis
     * la charge ; la ligne doit tenir sur la largeur de la colonne */
    char bus[16];
    uint32_t bus_khz = platform_bus_khz();
    if (bus_khz % 1000u)
        snprintf(bus, sizeof bus, "%lu,%lu", (unsigned long)(bus_khz / 1000u), (unsigned long)(bus_khz % 1000u / 100u));
    else
        snprintf(bus, sizeof bus, "%lu", (unsigned long)(bus_khz / 1000u));
    snprintf(buf, sizeof(buf),
             "%s\n%s%s%s\n%s%s%u kbit/s\n%u / 100\n%lu\n%lu\n%lu corrigés, %lu échecs\n%lu\n"
             "C100 %s, firmware %u\nradio %s  ·  module %s\n%u MHz (bus %s) à %u %%  ·  Ethernet %s\n%s",
             ui_state_text(r->state), r->sid ? r->label : "—", r->sid ? "  ·  " : "", r->channel,
             r->format[0] ? r->format : "—", r->format[0] ? "  ·  " : "  ", r->bitrate,
             r->signal, (unsigned long)r->au_ok, (unsigned long)r->au_bad,
             (unsigned long)r->rs_fixed, (unsigned long)r->rs_failed, (unsigned long)r->sync_lost,
             r->dongle_id[0] ? r->dongle_id : "?", r->dongle_fw, platform_version_number(),
             ui_gh.modem_version[0] ? ui_gh.modem_version : "non relié", mhz, bus, load,
             platform_eth_state(), sync);
    ui_set_text(lbl_diag_v, buf);
    char offer[48];
    bool is_new = ui_github_offer(offer, sizeof offer);
    snprintf(buf, sizeof(buf), LV_SYMBOL_REFRESH "  %s", is_new ? offer : "Mises à jour");
    ui_set_text(lbl_maj, buf);
    ui_set_text_color(lbl_maj, is_new ? UI_COL_ACCENT : UI_COL_TEXT);
}

/* --- Écran --------------------------------------------------------------- */

static lv_obj_t *add_tab(const char *name)
{
    lv_obj_t *t = lv_tabview_add_tab(tabview, name);
    lv_obj_set_style_pad_all(t, 24, 0);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    return t;
}

lv_obj_t *scr_settings_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    ui_header(scr, "Réglages", UI_SCR_RADIO);

    tabview = lv_tabview_create(scr);
    lv_tabview_set_tab_bar_position(tabview, LV_DIR_LEFT);
    lv_tabview_set_tab_bar_size(tabview, TAB_W);
    lv_obj_set_size(tabview, UI_W, UI_H - UI_HEADER_H);
    lv_obj_set_pos(tabview, 0, UI_HEADER_H);
    lv_obj_set_style_bg_color(tabview, UI_COL_BG, 0);
    lv_obj_t *content = lv_tabview_get_content(tabview);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);   /* pas de glissement entre onglets */

    lv_obj_t *t = add_tab(UI_SYM_CLOCK "  Heure");
    build_time(t);
    t = add_tab(UI_SYM_SUN "  Affichage");
    build_display(t);
    t = add_tab(LV_SYMBOL_VOLUME_MAX "  Son");
    build_sound(t);
    t = add_tab(UI_SYM_TOWER "  Stations");
    build_stations(t);
    t = add_tab(LV_SYMBOL_BLUETOOTH "  Bluetooth");
    ui_bt_build_tab(t, ROW_W);
    t = add_tab(LV_SYMBOL_WIFI "  Wi-Fi");
    ui_wifi_build_tab(t, ROW_W);
    t = add_tab(UI_SYM_INFO "  Infos");
    build_info(t);

    lv_obj_t *bar = lv_tabview_get_tab_bar(tabview);
    lv_obj_set_style_bg_color(bar, UI_COL_PANEL, 0);
    lv_obj_set_style_pad_top(bar, 8, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(bar); i++) {
        lv_obj_t *b = lv_obj_get_child(bar, (int32_t)i);
        lv_obj_set_style_text_font(b, &ui_font_20, 0);
        lv_obj_set_style_text_color(b, UI_COL_DIM, 0);
        lv_obj_set_style_text_color(b, UI_COL_ACCENT, LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(b, UI_COL_BTN, LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_border_color(b, UI_COL_ACCENT, LV_STATE_CHECKED);
        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_LEFT, LV_STATE_CHECKED);
        lv_obj_set_style_border_width(b, 4, LV_STATE_CHECKED);
        lv_obj_set_style_pad_left(b, 16, 0);
        lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_height(b, 56);      /* sept onglets dans la hauteur de l'écran */
        lv_obj_set_flex_grow(b, 0);
    }
    /* LVGL 9.2 ne recalcule la taille du bouton actif qu'à un changement d'état */
    lv_tabview_set_active(tabview, 1, LV_ANIM_OFF);
    lv_tabview_set_active(tabview, 0, LV_ANIM_OFF);
    return scr;
}

void scr_settings_tab(int tab)
{
    lv_tabview_set_active(tabview, (uint32_t)tab, LV_ANIM_OFF);
}

void scr_settings_enter(void)
{
    settings_t *s = settings_get();
    if (s->auto_time)
        lv_obj_add_state(sw_auto, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(sw_auto, LV_STATE_CHECKED);
    time_form_load();
    lv_slider_set_value(sl_day, s->bright_day, LV_ANIM_OFF);
    lv_slider_set_value(sl_night, s->bright_night, LV_ANIM_OFF);
    display_values();
    lv_slider_set_value(sl_vmax, s->volume_max, LV_ANIM_OFF);
    cut_ref = cut_set = s->volume;
    cut_show();
    ttone_gen = UINT32_MAX;
    ttone_fill();
    if (s->key_click_off)
        lv_obj_remove_state(sw_click, LV_STATE_CHECKED);
    else
        lv_obj_add_state(sw_click, LV_STATE_CHECKED);
    char buf[48];
    snprintf(buf, sizeof(buf), "Volume maximal  %d", s->volume_max);
    lv_label_set_text(lbl_vmax, buf);
    eq_summary();

    int ens = 0;
    uint16_t seen[32];
    for (int i = 0; i < stations_count(); i++) {
        uint16_t eid = stations_get(i)->eid;
        bool known = false;
        for (int k = 0; k < ens && !known; k++)
            known = seen[k] == eid;
        if (!known && ens < 32)
            seen[ens++] = eid;
    }
    snprintf(buf, sizeof(buf), "%d stations sur %d multiplex", stations_count(), ens);
    lv_label_set_text(lbl_count, buf);
}

void scr_settings_refresh(void)
{
    char buf[64];
    int64_t last = clock_last_dab_sync();
    if (last) {
        struct tm t;
        clock_local(last, &t);
        snprintf(buf, sizeof(buf), "Dernière mise à l'heure par le DAB : %d %s à %02d:%02d",
                 t.tm_mday, ui_month_short[t.tm_mon], t.tm_hour, t.tm_min);
    } else {
        snprintf(buf, sizeof(buf), "Pas encore reçue du DAB (allumez la radio).");
    }
    ui_set_text(lbl_sync, buf);
    if (lv_tabview_get_tab_active(tabview) == UI_TAB_SOUND) {
        eq_summary();       /* la fenêtre de l'égaliseur vient peut-être de changer le préréglage */
        ttone_fill();
    }
    if (lv_tabview_get_tab_active(tabview) == UI_TAB_BT)
        ui_bt_refresh_tab();
    if (lv_tabview_get_tab_active(tabview) == UI_TAB_WIFI)
        ui_wifi_refresh_tab();
    if (lv_tabview_get_tab_active(tabview) == UI_TAB_INFO)
        refresh_info();
}
