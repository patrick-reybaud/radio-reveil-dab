/* Mise à jour sans fil : fenêtre qui lance le mode, affiche l'adresse de la page et sa clé, puis suit
 * le transfert. Ouvrir la fenêtre lance le mode, la fermer l'arrête : boîtier fermé, c'est la seule
 * façon de remplacer les micrologiciels. Tant qu'elle est ouverte, la radio ne s'endort pas et
 * l'écran reste éclairé : la clé doit se lire depuis l'ordinateur.
 *
 * La page s'ouvre par le réseau Wi-Fi de la maison, celui des réglages (onglet Wi-Fi). S'il n'est
 * pas réglé ou pas joignable, la fenêtre le dit et propose de le régler. Un module d'avant la
 * version 0.7.0 ouvre encore son propre réseau : il est alors affiché comme avant. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "fwupdate.h"
#include "ui_priv.h"

#define START_SLOW_MS 25000     /* le modem met quelques secondes à redémarrer en Wi-Fi */

static lv_obj_t *win;           /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *steps, *lbl_s1, *lbl_s2, *lbl_pw, *lbl_net, *lbl_key, *lbl_url, *lbl_lan, *lbl_step3;
static lv_obj_t *btn_wifi;
static bool to_wifi;            /* fermée pour régler le Wi-Fi : le mode reste lancé, sans le dire */
static lv_obj_t *btn_revert, *lbl_revert;
static uint32_t revert_armed;   /* premier appui sur « version précédente » : tick, 0 sinon */
#define REVERT_CONFIRM_MS 5000
static lv_obj_t *wait, *lbl_state, *lbl_hint, *bar;
static lv_obj_t *lbl_foot;
static uint32_t waiting_since;
static bool left_running;       /* fenêtre fermée par autre chose que sa croix, mode laissé en marche */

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
    if (i.phase == FWUP_OFF || i.phase == FWUP_INSTALLING)
        return;     /* déjà arrêté, ou tout est prêt : la carte redémarre de toute façon */
    /* Seule la croix arrête le mode. Un réveil, le minuteur ou le bouton du poste ferment toute
     * fenêtre : ils ne doivent pas faire échouer un envoi en cours. Le mode s'arrête alors seul
     * après 15 min sans fichier, et rouvrir la fenêtre le retrouve. */
    if (ui_modal_closed_by_user())
        fwupdate_mode(false);
    else if (!to_wifi)
        left_running = true;
    to_wifi = false;
}

/* Régler le réseau sans quitter le mode : la fenêtre du Wi-Fi prend la place, puis rend la main */
static void wifi_cb(lv_event_t *e)
{
    (void)e;
    to_wifi = true;
    ui_wifi_open(true);
}

bool ui_maj_shown(void)
{
    return win != NULL;
}

/* La fenêtre du Wi-Fi, ouverte d'ici, a été fermée par le poste (réveil, délai) : on ne revient pas
 * à la mise à jour, mais le mode tourne encore. Le dire, comme quand c'est cette fenêtre-ci. */
void ui_maj_left(void)
{
    fwupdate_info_t i;
    fwupdate_get(&i);
    if (i.phase != FWUP_OFF)
        left_running = true;
}

/* Retour du module à sa version précédente : deux appuis, le second dans les 5 s */
static void revert_cb(lv_event_t *e)
{
    (void)e;
    if (revert_armed && lv_tick_elaps(revert_armed) < REVERT_CONFIRM_MS) {
        revert_armed = 0;
        fwupdate_modem_revert();
        ui_toast("Le module reprend sa version précédente…");
    } else {
        revert_armed = lv_tick_get() | 1u;
    }
}

void ui_maj_open(void)
{
    /* le modem va quitter le Bluetooth et le Wi-Fi du replay : l'écoute en cours s'arrête proprement */
    if (replay_active())
        replay_stop();
    win = ui_modal_open("Mise à jour sans fil");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    /* Les textes et leur place dépendent du module : refresh() les pose */
    steps = zone(win);
    lbl_s1 = text(steps, "", &ui_font_20, UI_COL_TEXT, 0, 0);
    lv_obj_set_width(lbl_s1, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_s1, LV_LABEL_LONG_DOT);
    lbl_net = text(steps, "", &ui_font_36, UI_COL_ACCENT, 32, 34);
    lbl_pw = text(steps, "mot de passe", &ui_font_20, UI_COL_DIM, 330, 46);
    lbl_key = text(steps, "", &ui_font_36, UI_COL_ACCENT, 480, 34);
    lbl_s2 = text(steps, "", &ui_font_20, UI_COL_TEXT, 0, 106);
    lbl_url = text(steps, "", &ui_font_36, UI_COL_ACCENT, 32, 140);
    lbl_lan = text(steps, "", &ui_font_20, UI_COL_DIM, 32, 188);
    lbl_step3 = text(steps, "", &ui_font_20, UI_COL_TEXT, 0, 236);
    lv_obj_set_width(lbl_step3, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_step3, LV_LABEL_LONG_WRAP);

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
    btn_wifi = ui_btn(wait, LV_SYMBOL_WIFI "  Régler le Wi-Fi", &ui_font_20, wifi_cb, NULL);
    lv_obj_set_size(btn_wifi, 300, 60);
    lv_obj_set_pos(btn_wifi, 0, 236);
    to_wifi = false;

    lbl_foot = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_foot, UI_CONTENT_W - 300);
    lv_label_set_long_mode(lbl_foot, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_foot, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    btn_revert = ui_btn(win, "", &ui_font_16, revert_cb, NULL);
    lbl_revert = lv_obj_get_child(btn_revert, 0);
    lv_obj_set_size(btn_revert, 288, 44);
    lv_obj_align(btn_revert, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    revert_armed = 0;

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
    /* Le module garde sa version précédente dans sa seconde zone : on peut la lui faire reprendre,
     * sauf pendant qu'une version est à l'essai */
    if (revert_armed && lv_tick_elaps(revert_armed) >= REVERT_CONFIRM_MS)
        revert_armed = 0;
    show(btn_revert, ready && !i->modem_trial);
    if (lbl_revert)
        ui_set_text(lbl_revert, revert_armed ? "Confirmer : appuyez encore" : "Module : version précédente");
    lv_obj_set_style_bg_color(btn_revert, revert_armed ? UI_COL_RED : UI_COL_BTN, 0);

    /* Réseau à régler ou injoignable : seulement avec un module qui passe par celui de la maison */
    bool net_missing = i->phase == FWUP_STARTING && i->lan_only && (i->no_wifi || i->wifi_failed);
    show(btn_wifi, net_missing);

    switch (i->phase) {
    case FWUP_READY:
        show(lbl_net, !i->lan_only);
        show(lbl_pw, !i->lan_only);
        show(lbl_lan, !i->lan_only);
        ui_set_text(lbl_key, i->key);
        if (i->lan_only) {
            /* la page est sur le réseau de la maison : son adresse, puis la clé à lui donner */
            snprintf(buf, sizeof buf, "1.  Sur un appareil relié au réseau « %s », ouvrez cette page :", ui_wf.ssid);
            ui_set_text(lbl_s1, buf);
            snprintf(buf, sizeof buf, "http://%s", i->lan_ip);
            ui_set_text(lbl_url, buf);
            lv_obj_set_pos(lbl_url, 32, 34);
            ui_set_text(lbl_s2, "2.  Donnez-lui cette clé :");
            lv_obj_set_pos(lbl_key, 32, 140);
        } else {
            ui_set_text(lbl_s1, "1.  Sur l'ordinateur ou le téléphone, rejoignez ce réseau Wi-Fi :");
            ui_set_text(lbl_net, i->ssid);
            lv_obj_set_pos(lbl_key, 480, 34);
            ui_set_text(lbl_s2, "2.  Ouvrez cette page dans le navigateur :");
            snprintf(buf, sizeof buf, "http://%s", i->ap_ip);
            ui_set_text(lbl_url, buf);
            lv_obj_set_pos(lbl_url, 32, 140);
            if (i->lan_ip[0])
                snprintf(buf, sizeof buf, "ou, depuis le Wi-Fi de la maison : http://%s", i->lan_ip);
            else
                buf[0] = 0;
            ui_set_text(lbl_lan, buf);
        }
        ui_set_text(lbl_step3, i->modem_trial
                    ? "3.  Nouvelle version du module à l'essai : rechargez la page, ou attendez qu'elle "
                      "retrouve le module. C'est ce qui la confirme ; sans cela l'ancienne revient."
                    : i->lan_only ? "3.  Choisissez le fichier de la radio ou du module. La clé Radio France "
                                    "du replay se colle dans la même page."
                    : "3.  Choisissez le fichier de la radio ou du module, et donnez le mot de passe "
                      "ci-dessus comme clé.");
        lv_obj_set_style_text_color(lbl_step3, i->modem_trial ? UI_COL_ACCENT : UI_COL_TEXT, 0);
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
        if (app_restart_unwelcome()) {
            ui_set_text(lbl_state, "Tout est prêt : l'installation suivra");
            ui_set_text(lbl_hint, "Un réveil, un rappel ou le minuteur est en cours : la radio redémarrera ensuite.");
            break;
        }
        ui_set_text(lbl_state, "Tout est prêt : installation…");
        ui_set_text(lbl_hint, "L'écran s'éteint une vingtaine de secondes, puis la radio revient en veille. "
                              "Ne la débranchez pas.");
        break;
    default:
        if (net_missing && i->no_wifi) {
            ui_set_text(lbl_state, "Aucun réseau Wi-Fi n'est réglé");
            ui_set_text(lbl_hint, "La page de la mise à jour s'ouvre par le réseau de la maison. Réglez-le : "
                                  "la mise à jour reprendra ici.");
        } else if (net_missing) {
            snprintf(buf, sizeof buf, "Réseau « %s » injoignable", ui_wf.ssid);
            ui_set_text(lbl_state, buf);
            ui_set_text(lbl_hint, "Le module réessaie toutes les quinze secondes. Vérifiez la box, ou "
                                  "choisissez un autre réseau.");
        } else if (i->lan_only) {
            snprintf(buf, sizeof buf, "Connexion au réseau « %s »…", ui_wf.ssid);
            ui_set_text(lbl_state, buf);
            ui_set_text(lbl_hint, "Le Bluetooth est coupé pendant la mise à jour.");
        } else {
            ui_set_text(lbl_state, "Le module Wi-Fi démarre…");
            ui_set_text(lbl_hint, lv_tick_elaps(waiting_since) > START_SLOW_MS
                                      ? "Il ne répond pas. Fermez cette fenêtre et recommencez ; si rien ne change, "
                                        "débranchez la radio une minute."
                                      : "Le Bluetooth est coupé pendant la mise à jour.");
        }
        break;
    }

    bool warn = false;
    if (i->error[0])
        snprintf(buf, sizeof buf, "Échec : %s. Rien n'a été installé.", i->error);
    else if (i->modem_refused)
        snprintf(buf, sizeof buf, "La nouvelle version du module n'a pas été confirmée : l'ancienne est revenue.");
    else if (i->modem_new[0])
        snprintf(buf, sizeof buf, "Module mis à jour : version %s, confirmée.", i->modem_new);
    else if ((warn = !i->can_revert))
        snprintf(buf, sizeof buf, LV_SYMBOL_WARNING "  Chargeur de la radio ancien : une version défectueuse ne "
                                  "serait pas annulée. À reflasher par câble.");
    else if ((warn = i->modem_boot_old))
        snprintf(buf, sizeof buf, LV_SYMBOL_WARNING "  Chargeur du module sans retour arrière : à reflasher par câble.");
    else if (i->result == FWUP_REFUSED)
        snprintf(buf, sizeof buf, "La dernière mise à jour%s%s%s n'a pas marché : la version précédente a été remise.",
                 i->result_version[0] ? " (version " : "", i->result_version, i->result_version[0] ? ")" : "");
    else
        snprintf(buf, sizeof buf, "Une version qui ne marche pas est remplacée d'elle-même par la précédente.");
    ui_set_text(lbl_foot, buf);
    lv_obj_set_style_text_color(lbl_foot, i->error[0] || i->modem_refused ? UI_COL_RED : warn ? UI_COL_ACCENT : UI_COL_DIM, 0);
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
    if (left_running) {
        left_running = false;
        ui_toast("Mise à jour : le mode reste lancé");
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
