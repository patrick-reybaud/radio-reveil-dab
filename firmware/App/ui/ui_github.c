/* Mises à jour par GitHub : fenêtre ouverte depuis Réglages › Infos, et annonce d'une nouvelle
 * version. La recherche et l'installation sont dans majauto.c ; ici, on les montre. L'envoi d'un
 * fichier par la page web (ui_maj.c) reste à portée, en secours. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "settings.h"
#include "ui_priv.h"

majauto_info_t ui_gh;

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *lbl_now, *lbl_state, *lbl_sub, *bar, *btn_main, *lbl_main, *btn_web;
static lv_obj_t *sw_daily, *sw_auto, *lbl_auto;

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == win)
        win = NULL;
}

bool ui_github_busy(void)
{
    return win && ui_gh.phase != MAJAUTO_IDLE;
}

static void refresh(void);

static void main_cb(lv_event_t *e)
{
    (void)e;
    if (ui_gh.phase != MAJAUTO_IDLE)
        majauto_cancel();
    else if (ui_gh.radio_new || ui_gh.module_new)
        majauto_install();
    else
        majauto_check();
    majauto_get(&ui_gh);
    refresh();
}

static void web_cb(lv_event_t *e)
{
    (void)e;
    ui_maj_open();
}

static void daily_cb(lv_event_t *e)
{
    settings_get()->maj_manual = !lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
    refresh();
}

static void auto_cb(lv_event_t *e)
{
    settings_get()->maj_auto = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    settings_save();
}

/* « Version 0.9.1 », ou « Module 0.8.1 » si lui seul change */
static void name_text(char *buf, size_t n)
{
    snprintf(buf, n, ui_gh.radio_new ? "Version %s" : "Module %s", ui_gh.radio_new ? ui_gh.radio_version : ui_gh.module_version);
}

bool ui_github_offer(char *buf, size_t n)
{
    if (!ui_gh.radio_new && !ui_gh.module_new)
        return false;
    char name[32];
    name_text(name, sizeof name);
    snprintf(buf, n, "%s disponible", name);
    return true;
}

static void checked_text(char *buf, size_t n)
{
    if (!ui_gh.checked_utc) {
        snprintf(buf, n, "%s", settings_get()->maj_manual ? "La radio ne cherche que si on le lui demande."
                                                          : "La radio cherche d'elle-même une fois par jour, quand elle est en veille.");
        return;
    }
    struct tm t, now;
    clock_local(ui_gh.checked_utc, &t);
    clock_now(&now);
    if (t.tm_yday == now.tm_yday && t.tm_year == now.tm_year)
        snprintf(buf, n, "Vérifié aujourd'hui à %02d:%02d.", t.tm_hour, t.tm_min);
    else
        snprintf(buf, n, "Vérifié le %d %s à %02d:%02d.", t.tm_mday, ui_month_long[t.tm_mon], t.tm_hour, t.tm_min);
}

static void refresh(void)
{
    const settings_t *s = settings_get();
    char buf[200], name[48];
    bool offer = ui_gh.radio_new || ui_gh.module_new, red = false;
    snprintf(buf, sizeof buf, "En place : radio %s, module %s", platform_version_number(),
             ui_gh.modem_version[0] ? ui_gh.modem_version : "non relié");
    ui_set_text(lbl_now, buf);

    const char *act = NULL;
    switch (ui_gh.phase) {
    case MAJAUTO_CHECKING:
        ui_set_text(lbl_state, "Recherche d'une nouvelle version…");
        ui_set_text(lbl_sub, "");
        act = "Abandonner";
        break;
    case MAJAUTO_INSTALLING:
        ui_set_text(lbl_state, ui_gh.step);
        ui_set_text(lbl_sub, ui_gh.radio_new ? "Ne débranchez pas la radio. Le Bluetooth est coupé pendant ce temps, "
                                               "et le poste redémarre à la fin."
                                             : "Ne débranchez pas la radio. Le Bluetooth est coupé pendant ce temps.");
        act = ui_gh.can_cancel ? "Abandonner" : NULL;
        break;
    default:
        if (offer) {
            name_text(name, sizeof name);
            snprintf(buf, sizeof buf, "%s disponible", name);
            ui_set_text(lbl_state, buf);
        } else {
            ui_set_text(lbl_state, ui_gh.error[0] ? "La recherche n'a pas abouti"
                                   : ui_gh.checked_utc ? "Le poste est à jour" : "Rien n'a encore été cherché");
        }
        if (ui_gh.error[0]) {
            snprintf(buf, sizeof buf, "%s%s.", offer ? "Pas installée : " : "", ui_gh.error);
            if (!offer && buf[0] >= 'a' && buf[0] <= 'z')
                buf[0] = (char)(buf[0] - 32);
            red = true;
        } else if (offer) {
            snprintf(buf, sizeof buf, "%s", ui_gh.note);
        } else {
            checked_text(buf, sizeof buf);
        }
        ui_set_text(lbl_sub, buf);
        act = offer ? "Installer" : "Chercher maintenant";
        break;
    }
    lv_obj_set_style_text_color(lbl_state, offer && ui_gh.phase == MAJAUTO_IDLE ? UI_COL_ACCENT : UI_COL_TEXT, 0);
    lv_obj_set_style_text_color(lbl_sub, red ? UI_COL_RED : UI_COL_DIM, 0);
    if (act) {
        ui_set_text(lbl_main, act);
        lv_obj_remove_flag(btn_main, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(btn_main, LV_OBJ_FLAG_HIDDEN);
    }
    if (ui_gh.phase == MAJAUTO_INSTALLING && ui_gh.percent >= 0) {
        lv_bar_set_value(bar, ui_gh.percent, LV_ANIM_OFF);
        lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    }
    /* la page web et GitHub se partagent le même mode : pas les deux à la fois */
    if (ui_gh.phase == MAJAUTO_IDLE)
        lv_obj_remove_state(btn_web, LV_STATE_DISABLED);
    else
        lv_obj_add_state(btn_web, LV_STATE_DISABLED);
    if (s->maj_manual)
        lv_obj_add_state(sw_auto, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(sw_auto, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(lbl_auto, s->maj_manual ? UI_COL_FAINT : UI_COL_TEXT, 0);
}

static lv_obj_t *switch_row(const char *label, int32_t y, bool on, lv_event_cb_t cb, lv_obj_t **out)
{
    lv_obj_t *l = ui_label(win, label, &ui_font_20, UI_COL_TEXT);
    lv_obj_set_pos(l, 0, y + 8);
    lv_obj_t *sw = lv_switch_create(win);
    ui_style_switch(sw);
    lv_obj_align(sw, LV_ALIGN_TOP_RIGHT, 0, y);
    if (on)
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    if (out)
        *out = l;
    return sw;
}

void ui_github_open(void)
{
    const settings_t *s = settings_get();
    win = ui_modal_open("Mises à jour");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    lbl_now = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(lbl_now, 0, 0);
    lbl_state = ui_label(win, "", &ui_font_28, UI_COL_TEXT);
    lv_obj_set_pos(lbl_state, 0, 30);
    lbl_sub = ui_label(win, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_sub, 0, 72);
    lv_obj_set_size(lbl_sub, UI_CONTENT_W, 2 * lv_font_get_line_height(&ui_font_20) + 4);
    lv_label_set_long_mode(lbl_sub, LV_LABEL_LONG_DOT);
    bar = lv_bar_create(win);
    lv_obj_set_size(bar, UI_CONTENT_W, 12);
    lv_obj_set_pos(bar, 0, 130);
    lv_obj_set_style_bg_color(bar, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, UI_COL_ACCENT, LV_PART_INDICATOR);
    btn_main = ui_btn(win, "", &ui_font_20, main_cb, NULL);
    lbl_main = lv_obj_get_child(btn_main, 0);
    lv_obj_set_size(btn_main, 320, 60);
    lv_obj_set_pos(btn_main, 0, 156);

    sw_daily = switch_row("Chercher une fois par jour", 236, !s->maj_manual, daily_cb, NULL);
    sw_auto = switch_row("Installer sans demander, en veille et le jour", 288, s->maj_auto != 0, auto_cb, &lbl_auto);

    lv_obj_t *l = ui_label(win, "Une version qui ne marche pas est remplacée d'elle-même par la précédente.",
                           &ui_font_16, UI_COL_FAINT);
    lv_obj_set_width(l, UI_CONTENT_W - 260);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    btn_web = ui_btn(win, "Par la page web", &ui_font_16, web_cb, NULL);
    lv_obj_set_size(btn_web, 240, 44);
    lv_obj_align(btn_web, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    majauto_get(&ui_gh);
    refresh();
}

/* Lue à chaque ui_tick() : l'onglet Infos, l'écran principal et cette fenêtre s'en servent */
void ui_github_tick(void)
{
    static majauto_phase_t last;
    static char told[2 * MAJ_VERSION_MAX];
    majauto_get(&ui_gh);

    /* Une nouvelle version est annoncée une fois, quand l'écran principal est affiché : elle a été
     * trouvée en veille, personne n'était là. Pas si elle doit s'installer toute seule. */
    char name[sizeof told], buf[80];
    snprintf(name, sizeof name, "%s/%s", ui_gh.radio_new ? ui_gh.radio_version : "", ui_gh.module_new ? ui_gh.module_version : "");
    bool offer = ui_github_offer(buf, sizeof buf);
    if (offer && ui_gh.phase == MAJAUTO_IDLE && strcmp(name, told) && (win || ui_current() == UI_SCR_RADIO)) {
        snprintf(told, sizeof told, "%s", name);
        if (!win && (!settings_get()->maj_auto || ui_gh.error[0])) {
            strncat(buf, " : Réglages, Infos", sizeof buf - strlen(buf) - 1);
            ui_toast(buf);
        }
    }
    /* Installation demandée puis fenêtre fermée : dire qu'elle a échoué. En veille, rien ne s'allume. */
    if (last == MAJAUTO_INSTALLING && ui_gh.phase == MAJAUTO_IDLE && !win && ui_gh.error[0] && app_mode() == APP_RADIO)
        ui_toast("La mise à jour n'a pas abouti");
    last = ui_gh.phase;
    if (win)
        refresh();
}
