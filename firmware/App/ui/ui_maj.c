/* Mise à jour sans fil : fenêtre qui lance le mode, affiche le réseau, la clé et l'adresse de la page,
 * puis suit le transfert. Ouvrir la fenêtre lance le mode, la fermer l'arrête : boîtier fermé, c'est
 * la seule façon de remplacer les micrologiciels. Tant qu'elle est ouverte, la radio ne s'endort pas
 * et l'écran reste éclairé : la clé doit se lire depuis l'ordinateur. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "fwupdate.h"
#include "ui_priv.h"

#define START_SLOW_MS 25000     /* le modem met quelques secondes à redémarrer en Wi-Fi */

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *steps, *lbl_net, *lbl_key, *lbl_url, *lbl_lan;
static lv_obj_t *wait, *lbl_state, *lbl_hint, *bar;
static lv_obj_t *lbl_foot;
static uint32_t waiting_since;

static lv_obj_t *zone(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, UI_CONTENT_W, UI_CONTENT_H - 56);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *font, lv_color_t col, int x, int y)
{
    lv_obj_t *l = ui_label(parent, t, font, col);
    lv_obj_set_pos(l, x, y);
    return l;
}

static void show(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    fwupdate_info_t i;
    fwupdate_get(&i);
    /* tout est prêt : la carte redémarre de toute façon */
    if (i.phase != FWUP_OFF && i.phase != FWUP_INSTALLING)
        fwupdate_mode(false);
}

bool ui_maj_shown(void)
{
    return win != NULL;
}

void ui_maj_open(void)
{
    win = ui_modal_open("Mise à jour sans fil");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    steps = zone(win);
    text(steps, "1.  Sur l'ordinateur ou le téléphone, rejoignez ce réseau Wi-Fi :", &ui_font_20, UI_COL_TEXT, 0, 0);
    lbl_net = text(steps, "", &ui_font_36, UI_COL_ACCENT, 32, 34);
    text(steps, "mot de passe", &ui_font_20, UI_COL_DIM, 330, 46);
    lbl_key = text(steps, "", &ui_font_36, UI_COL_ACCENT, 480, 34);
    text(steps, "2.  Ouvrez cette page dans le navigateur :", &ui_font_20, UI_COL_TEXT, 0, 106);
    lbl_url = text(steps, "", &ui_font_36, UI_COL_ACCENT, 32, 140);
    lbl_lan = text(steps, "", &ui_font_20, UI_COL_DIM, 32, 188);
    text(steps, "3.  Choisissez le fichier de la radio ou du module, et donnez le mot de passe\n"
                "     ci-dessus comme clé.", &ui_font_20, UI_COL_TEXT, 0, 236);

    wait = zone(win);
    lbl_state = text(wait, "", &ui_font_28, UI_COL_TEXT, 0, 60);
    bar = lv_bar_create(wait);
    lv_obj_set_size(bar, UI_CONTENT_W, 16);
    lv_obj_set_pos(bar, 0, 116);
    lv_obj_set_style_bg_color(bar, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, UI_COL_ACCENT, LV_PART_INDICATOR);
    lbl_hint = text(wait, "", &ui_font_20, UI_COL_DIM, 0, 152);
    lv_obj_set_width(lbl_hint, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_hint, LV_LABEL_LONG_WRAP);

    lbl_foot = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_foot, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_foot, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_foot, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    waiting_since = lv_tick_get();
    fwupdate_mode(true);
    ui_maj_tick();
}

static void refresh(const fwupdate_info_t *i)
{
    char buf[160];
    bool ready = i->phase == FWUP_READY;
    show(steps, ready);
    show(wait, !ready);
    show(bar, i->phase == FWUP_RECEIVING);
    if (i->phase != FWUP_STARTING)
        waiting_since = lv_tick_get();

    switch (i->phase) {
    case FWUP_READY:
        ui_set_text(lbl_net, i->ssid);
        ui_set_text(lbl_key, i->key);
        snprintf(buf, sizeof buf, "http://%s", i->ap_ip);
        ui_set_text(lbl_url, buf);
        if (i->lan_ip[0])
            snprintf(buf, sizeof buf, "ou, depuis le Wi-Fi de la maison : http://%s", i->lan_ip);
        else
            buf[0] = 0;
        ui_set_text(lbl_lan, buf);
        break;
    case FWUP_PREPARING:
        ui_set_text(lbl_state, "Un fichier arrive : préparation…");
        ui_set_text(lbl_hint, "");
        break;
    case FWUP_SAVING:
        ui_set_text(lbl_state, "Fichier reçu : vérification…");
        ui_set_text(lbl_hint, "La version en place est mise de côté avant d'être remplacée.");
        break;
    case FWUP_RECEIVING:
        snprintf(buf, sizeof buf, "Réception  %u %%", i->percent);
        ui_set_text(lbl_state, buf);
        lv_bar_set_value(bar, i->percent, LV_ANIM_OFF);
        ui_set_text(lbl_hint, "Fermer cette fenêtre abandonne la mise à jour.");
        break;
    case FWUP_INSTALLING:
        ui_set_text(lbl_state, "Tout est prêt : installation…");
        ui_set_text(lbl_hint, "L'écran s'éteint une vingtaine de secondes, puis la radio revient en veille. "
                              "Ne la débranchez pas.");
        break;
    default:
        ui_set_text(lbl_state, "Le module Wi-Fi démarre…");
        ui_set_text(lbl_hint, lv_tick_elaps(waiting_since) > START_SLOW_MS
                                  ? "Il ne répond pas. Fermez cette fenêtre et recommencez ; si rien ne change, "
                                    "débranchez la radio une minute."
                                  : "Le Bluetooth est coupé pendant la mise à jour.");
        break;
    }

    if (i->error[0])
        snprintf(buf, sizeof buf, "Échec : %s. Rien n'a été installé, vous pouvez recommencer.", i->error);
    else if (i->modem_new[0])
        snprintf(buf, sizeof buf, "Module mis à jour : version %s.", i->modem_new);
    else if (!i->can_revert)
        snprintf(buf, sizeof buf, LV_SYMBOL_WARNING "  Chargeur ancien : une version défectueuse ne pourrait pas être "
                                  "annulée. Mettez-le à jour par câble avant de fermer le boîtier.");
    else if (i->result == FWUP_REFUSED)
        snprintf(buf, sizeof buf, "La dernière mise à jour%s%s%s n'a pas marché : la version précédente a été remise.",
                 i->result_version[0] ? " (version " : "", i->result_version, i->result_version[0] ? ")" : "");
    else
        snprintf(buf, sizeof buf, "Une version qui ne marche pas est remplacée d'elle-même par la précédente.");
    ui_set_text(lbl_foot, buf);
    lv_obj_set_style_text_color(lbl_foot, i->error[0] ? UI_COL_RED
                                          : !i->can_revert && !i->modem_new[0] ? UI_COL_ACCENT : UI_COL_DIM, 0);
}

void ui_maj_tick(void)
{
    static uint32_t news;
    fwupdate_info_t i;
    fwupdate_get(&i);
    if (i.news != news) {
        news = i.news;
        char msg[80];
        if (!i.result_version[0])
            snprintf(msg, sizeof msg, i.result == FWUP_REFUSED ? "Mise à jour refusée, version précédente remise"
                                                               : "Radio mise à jour");
        else
            snprintf(msg, sizeof msg, i.result == FWUP_REFUSED ? "Version %s refusée, précédente remise"
                                                               : "Radio mise à jour : version %s", i.result_version);
        ui_toast(msg);
    }
    if (!win)
        return;
    if (i.phase == FWUP_OFF) {       /* arrêté de lui-même après 15 min sans fichier, ou arrêt complet */
        ui_modal_close();
        ui_toast("Mode mise à jour arrêté");
        return;
    }
    app_user_activity();
    refresh(&i);
}
