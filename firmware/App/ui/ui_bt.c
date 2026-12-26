/* Bluetooth : onglet des réglages, recherche d'enceintes, notifications de connexion. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "ui_priv.h"

btctl_status_t ui_bt;

static lv_obj_t *lbl_phone, *lbl_phone_hint, *lbl_spk, *btn_search, *btn_disc, *lbl_note;
static lv_obj_t *btn_retry, *btn_forget;    /* enceinte gardée mais absente : deux demi-touches */
static lv_obj_t *btn_duo, *lbl_duo;         /* ce que fait le haut-parleur du poste quand l'enceinte joue */
#define DUO_Y 256
#define DUO_H 52
#define NOTE_Y 262
static lv_obj_t *scan_list, *lbl_scan_state;    /* fenêtre de recherche, NULL si fermée */
static uint32_t scan_sig = UINT32_MAX;

/* ---------------------------------------------------------------- recherche d'enceintes */

typedef struct {
    char addr[18];
    char name[BTCTL_NAME_MAX];
} pick_t;
static pick_t picks[BTCTL_FOUND_MAX];

static void pick_cb(lv_event_t *e)
{
    const pick_t *p = lv_event_get_user_data(e);
    char msg[80];
    btctl_speaker_connect(p->addr, p->name);
    snprintf(msg, sizeof msg, "Connexion à %s…", p->name[0] ? p->name : p->addr);
    ui_modal_close();
    ui_toast(msg);
}

/* Barres de niveau reçu, comme sur l'écran radio : 1 à 4 */
static const char *rssi_text(int rssi)
{
    return rssi >= -60 ? "signal fort" : rssi >= -75 ? "signal moyen" : "signal faible";
}

static void scan_rebuild(void)
{
    static btctl_device_t dev[BTCTL_FOUND_MAX];   /* hors de la pile de la tâche principale */
    int n = btctl_found_list(dev, BTCTL_FOUND_MAX);
    /* Reconstruire seulement si la liste a changé : un appui en cours ne doit pas être perdu */
    uint32_t sig = (uint32_t)n;
    for (int i = 0; i < n; i++)
        sig = sig * 31u + (uint32_t)strlen(dev[i].name) * 7u + (uint8_t)dev[i].addr[16];
    if (sig == scan_sig)
        return;
    scan_sig = sig;
    lv_obj_clean(scan_list);
    if (!n) {
        lv_obj_t *l = ui_label(scan_list, "Aucun appareil audio pour l'instant.", &ui_font_20, UI_COL_FAINT);
        lv_obj_set_style_pad_top(l, 24, 0);
        return;
    }
    for (int i = 0; i < n; i++) {
        snprintf(picks[i].addr, sizeof picks[i].addr, "%s", dev[i].addr);
        snprintf(picks[i].name, sizeof picks[i].name, "%s", dev[i].name);
        lv_obj_t *row = ui_btn(scan_list, NULL, NULL, pick_cb, &picks[i]);
        lv_obj_set_size(row, LV_PCT(100), 64);
        lv_obj_set_style_pad_hor(row, 20, 0);
        lv_obj_t *nl = ui_label(row, dev[i].name[0] ? dev[i].name : "Appareil sans nom", &ui_font_20,
                                dev[i].name[0] ? UI_COL_TEXT : UI_COL_DIM);
        lv_obj_set_width(nl, UI_CONTENT_W - 300);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *sl = ui_label(row, rssi_text(dev[i].rssi), &ui_font_16, UI_COL_DIM);
        lv_obj_align(sl, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

bool ui_bt_scan_shown(void)
{
    return scan_list != NULL;
}

static void scan_deleted_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != scan_list)
        return;     /* une fenêtre précédente, supprimée après la réouverture */
    /* fenêtre fermée (croix, choix d'une enceinte ou autre fenêtre) : fin de la recherche */
    scan_list = NULL;
    lbl_scan_state = NULL;
    if (ui_bt.scanning)
        btctl_scan(false);
}

void ui_bt_scan_open(void)
{
    lv_obj_t *c = ui_modal_open("Enceintes Bluetooth");
    lbl_scan_state = ui_label(c, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_scan_state, UI_CONTENT_W);
    lv_obj_set_pos(lbl_scan_state, 0, 0);
    scan_list = lv_obj_create(c);
    lv_obj_remove_style_all(scan_list);
    lv_obj_set_size(scan_list, UI_CONTENT_W, UI_CONTENT_H - 40);
    lv_obj_set_pos(scan_list, 0, 40);
    lv_obj_set_flex_flow(scan_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scan_list, 8, 0);
    lv_obj_set_scroll_dir(scan_list, LV_DIR_VER);
    lv_obj_add_event_cb(scan_list, scan_deleted_cb, LV_EVENT_DELETE, NULL);
    scan_sig = UINT32_MAX;
    btctl_scan(true);
    btctl_get(&ui_bt);
    scan_rebuild();
}

static void scan_refresh(void)
{
    if (!scan_list)
        return;
    ui_set_text(lbl_scan_state, ui_bt.scanning
                ? "Recherche en cours : mettez l'enceinte en appairage, puis touchez son nom."
                : "Recherche arrêtée.");
    scan_rebuild();
}

/* ---------------------------------------------------------------- enceinte qu'on n'a pas pu joindre */

/* Ce qui s'est passé, d'après la cause donnée par le module (btctl.h), et ce qu'on peut y faire.
 * Boîtier fermé, l'utilisateur n'a que l'écran pour le savoir : le numéro de la cause est affiché
 * aussi, pour qui voudra la rapporter. `what` suit le nom de l'enceinte. */
static void fail_texts(uint8_t code, const char **what, const char **advice)
{
    static const char *again = "Éteignez-la, rallumez-la, puis recommencez.";
    switch (code) {
    case 0x67:      /* liaison refusée faute de place */
    case 0x39:      /* son récepteur est pris */
        *what = "est occupée par un autre appareil";
        *advice = "Elle est sans doute reliée au téléphone : sur celui-ci, déconnectez-la ou oubliez-la, puis recommencez.";
        break;
    case 0x04:      /* pas de réponse à l'appel */
        *what = "ne répond pas";
        *advice = "Est-elle allumée, à portée, en appairage si c'est la première fois ? Reliée au téléphone, elle ne "
                  "répond plus : déconnectez-la de celui-ci.";
        break;
    case 0x05:      /* clé d'appairage refusée, absente, appairage interdit */
    case 0x06:
    case 0x18:
    case 0x63:
    case 0x66:
        *what = "refuse l'appairage";
        *advice = "Remettez-la en appairage, puis recommencez.";
        break;
    case 0x82:      /* pas de service audio chez elle */
        *what = "ne reçoit pas de son Bluetooth";
        *advice = "Cet appareil n'est pas une enceinte.";
        break;
    case 0xF1:      /* reliée, flux jamais ouvert */
        *what = "s'est reliée, mais le son ne s'ouvre pas";
        *advice = again;
        break;
    case 0:         /* module d'avant la version 0.12.0 : cause non dite */
        *what = "injoignable";
        *advice = "";
        break;
    default:
        if ((code & 0xF0) == 0xA0) {    /* une demande AVDTP refusée par elle */
            *what = "s'est reliée, mais refuse le son du poste";
            *advice = again;
        } else {
            *what = "a perdu la liaison pendant la connexion";
            *advice = "Rapprochez-la du poste, puis recommencez.";
        }
        break;
    }
}

/* ---------------------------------------------------------------- onglet des réglages */

static void search_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_bt.modem) {
        ui_toast("Module Bluetooth absent");
        return;
    }
    ui_bt_scan_open();
}

static void disconnect_cb(lv_event_t *e)
{
    (void)e;
    btctl_speaker_disconnect();
    ui_toast("Retour au haut-parleur du poste");
}

/* Enceinte gardée mais absente : on la rappelle tout de suite. Le module ne le fait pas de lui-même
 * pendant que le téléphone joue ; sans cette touche, il fallait l'oublier puis l'appairer de nouveau. */
static void retry_cb(lv_event_t *e)
{
    (void)e;
    char msg[80];
    snprintf(msg, sizeof msg, "Connexion à %s…", ui_bt.speaker_name[0] ? ui_bt.speaker_name : "l'enceinte");
    btctl_speaker_retry();
    ui_toast(msg);
}

static void duo_cb(lv_event_t *e)
{
    (void)e;
    ui_duo_open();
}

static lv_obj_t *section(lv_obj_t *tab, const char *text, int y)
{
    lv_obj_t *l = ui_label(tab, text, &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 0, y);
    return l;
}

void ui_bt_build_tab(lv_obj_t *tab, int32_t row_w)
{
    section(tab, "Téléphone", 0);
    lbl_phone = ui_label(tab, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_phone, row_w);
    lv_label_set_long_mode(lbl_phone, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_phone, 0, 24);
    lbl_phone_hint = ui_label(tab, "", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_width(lbl_phone_hint, row_w);
    lv_label_set_long_mode(lbl_phone_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_phone_hint, 0, 56);

    section(tab, "Enceinte", 116);
    lbl_spk = ui_label(tab, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_spk, row_w);
    lv_label_set_long_mode(lbl_spk, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_spk, 0, 140);
    btn_search = ui_btn(tab, UI_SYM_SEARCH "  Rechercher une enceinte", &ui_font_20, search_cb, NULL);
    lv_obj_set_size(btn_search, row_w, 64);
    lv_obj_set_pos(btn_search, 0, 180);
    btn_disc = ui_btn(tab, LV_SYMBOL_CLOSE "  Déconnecter l'enceinte", &ui_font_20, disconnect_cb, NULL);
    lv_obj_set_size(btn_disc, row_w, 64);
    lv_obj_set_pos(btn_disc, 0, 180);
    lv_obj_set_style_bg_color(btn_disc, UI_COL_RED, 0);
    lv_obj_add_flag(btn_disc, LV_OBJ_FLAG_HIDDEN);
    int32_t half = (row_w - 12) / 2;
    btn_retry = ui_btn(tab, LV_SYMBOL_REFRESH "  Réessayer", &ui_font_20, retry_cb, NULL);
    lv_obj_set_size(btn_retry, half, 64);
    lv_obj_set_pos(btn_retry, 0, 180);
    lv_obj_add_flag(btn_retry, LV_OBJ_FLAG_HIDDEN);
    btn_forget = ui_btn(tab, LV_SYMBOL_CLOSE "  Déconnecter", &ui_font_20, disconnect_cb, NULL);
    lv_obj_set_size(btn_forget, half, 64);
    lv_obj_set_pos(btn_forget, row_w - half, 180);
    lv_obj_set_style_bg_color(btn_forget, UI_COL_RED, 0);
    lv_obj_add_flag(btn_forget, LV_OBJ_FLAG_HIDDEN);

    /* Le haut-parleur du poste quand l'enceinte joue : la touche dit le choix en cours et ouvre sa
     * fenêtre (ui_duo.c). Elle laisse sa place à la cause d'un échec, plus longue. */
    btn_duo = ui_btn(tab, NULL, NULL, duo_cb, NULL);
    lv_obj_set_size(btn_duo, row_w, DUO_H);
    lv_obj_set_pos(btn_duo, 0, DUO_Y);
    lbl_duo = ui_label(btn_duo, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_duo, row_w - 32);
    lv_label_set_long_mode(lbl_duo, LV_LABEL_LONG_DOT);
    lv_obj_align(lbl_duo, LV_ALIGN_LEFT_MID, 0, 0);

    /* note d'usage, ou ce qui a empêché de joindre l'enceinte au dernier essai (ui_bt_refresh_tab) */
    lbl_note = ui_label(tab, "", &ui_font_16, UI_COL_FAINT);
    lv_obj_set_width(lbl_note, row_w);
    lv_label_set_long_mode(lbl_note, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_note, 0, NOTE_Y);
}

void ui_bt_refresh_tab(void)
{
    const btctl_status_t *b = &ui_bt;
    char buf[128];
    if (!b->modem) {
        ui_set_text(lbl_phone, "Module Bluetooth absent");
        ui_set_text(lbl_phone_hint, "Le poste ne communique pas avec son module Bluetooth.");
    } else if (b->phone) {
        snprintf(buf, sizeof buf, LV_SYMBOL_BLUETOOTH "  %s%s", b->phone_name,
                 b->phone_playing ? "  ·  en lecture" : "  ·  connecté");
        ui_set_text(lbl_phone, buf);
        ui_set_text(lbl_phone_hint, b->speaker == BTCTL_SPK_ON
                                        ? "Le son du téléphone remplace la radio, et part vers l'enceinte."
                                        : "Le son du téléphone remplace la radio pendant la lecture.");
    } else {
        ui_set_text(lbl_phone, "Aucun téléphone connecté");
        snprintf(buf, sizeof buf, "Sur le téléphone, choisissez « %s » dans les appareils Bluetooth.",
                 b->local_name[0] ? b->local_name : "Tuner 1975");
        ui_set_text(lbl_phone_hint, buf);
    }
    ui_set_text_color(lbl_phone, b->phone ? UI_COL_TEXT : UI_COL_DIM);

    bool spk = b->speaker != BTCTL_SPK_NONE;
    if (b->speaker == BTCTL_SPK_ON)
        snprintf(buf, sizeof buf, LV_SYMBOL_BLUETOOTH "  %s  ·  son envoyé", b->speaker_name);
    else if (b->speaker == BTCTL_SPK_CONNECTING)
        snprintf(buf, sizeof buf, "Connexion à %s…", b->speaker_name[0] ? b->speaker_name : "l'enceinte");
    else if (b->speaker == BTCTL_SPK_WAIT)
        /* (le module ne la rappelle pas pendant que le téléphone joue : l'appel hacherait son son) */
        snprintf(buf, sizeof buf, LV_SYMBOL_BLUETOOTH "  %s  ·  %s", b->speaker_name[0] ? b->speaker_name : "Enceinte",
                 b->phone_playing ? "absente" : "absente, rappel automatique");
    else
        snprintf(buf, sizeof buf, "Aucune enceinte");
    ui_set_text(lbl_spk, buf);
    ui_set_text_color(lbl_spk, spk && b->speaker != BTCTL_SPK_WAIT ? UI_COL_TEXT : UI_COL_DIM);
    /* absente, et son adresse est connue : « Réessayer » à côté de « Déconnecter » */
    bool wait = b->speaker == BTCTL_SPK_WAIT && b->speaker_addr[0];
    ui_set_hidden(btn_search, spk);
    ui_set_hidden(btn_disc, !spk || wait);
    ui_set_hidden(btn_retry, !wait);
    ui_set_hidden(btn_forget, !wait);

    if (b->fail_shown && b->speaker != BTCTL_SPK_ON) {
        static char why[320];       /* hors de la pile de la tâche principale */
        const char *what, *advice;
        fail_texts(b->fail_code, &what, &advice);
        int n = snprintf(why, sizeof why, "Dernier essai : %s %s. %s", b->fail_name[0] ? b->fail_name : "l'enceinte", what, advice);
        if (b->fail_code && n > 0 && (size_t)n < sizeof why)
            snprintf(why + n, sizeof why - (size_t)n, " (cause %02X)", b->fail_code);
        ui_set_text(lbl_note, why);
        ui_set_text_color(lbl_note, UI_COL_ACCENT);
        ui_set_hidden(btn_duo, true);
        lv_obj_set_y(lbl_note, NOTE_Y);
    } else {
        snprintf(buf, sizeof buf, LV_SYMBOL_VOLUME_MAX "  Haut-parleur du poste : %s", ui_duo_label());
        ui_set_text(lbl_duo, buf);
        ui_set_hidden(btn_duo, false);
        ui_set_text(lbl_note, "Téléphone et enceinte peuvent être reliés ensemble : le son du poste part vers l'enceinte.");
        ui_set_text_color(lbl_note, UI_COL_FAINT);
        lv_obj_set_y(lbl_note, DUO_Y + DUO_H + 10);
    }
}

/* ---------------------------------------------------------------- notifications */

void ui_bt_tick(void)
{
    static btctl_status_t prev;
    static bool have_prev;
    static uint32_t phone_since;
    static bool phone_pending;
    btctl_get(&ui_bt);
    const btctl_status_t *b = &ui_bt;
    char msg[96];

    /* Pas de notification quand le poste s'endort : c'est lui qui coupe le Bluetooth, et le message
     * resterait sur l'horloge */
    if (have_prev && prev.modem && b->modem && !app_low_power_wanted()) {
        if (b->phone && !prev.phone) {
            phone_pending = true;      /* on attend son nom, qui suit la connexion */
            phone_since = lv_tick_get();
        }
        if (phone_pending && b->phone && (strcmp(b->phone_name, "Téléphone") || lv_tick_elaps(phone_since) > 2000)) {
            snprintf(msg, sizeof msg, LV_SYMBOL_BLUETOOTH "  %s connecté", b->phone_name);
            ui_toast(msg);
            phone_pending = false;
        }
        if (!b->phone && prev.phone) {
            phone_pending = false;
            ui_toast(LV_SYMBOL_BLUETOOTH "  Téléphone déconnecté");
        }
        if (b->speaker == BTCTL_SPK_ON && prev.speaker != BTCTL_SPK_ON) {
            snprintf(msg, sizeof msg, LV_SYMBOL_BLUETOOTH "  Son envoyé vers %s", b->speaker_name);
            ui_toast(msg);
        } else if (b->speaker == BTCTL_SPK_CONNECTING && prev.speaker == BTCTL_SPK_ON) {
            ui_toast(LV_SYMBOL_BLUETOOTH "  Enceinte perdue, nouvel essai…");
        }
        if (b->fail_seq != prev.fail_seq) {
            const char *what, *advice;
            fail_texts(b->fail_code, &what, &advice);
            snprintf(msg, sizeof msg, "%s %s", prev.speaker_name[0] ? prev.speaker_name : "Enceinte", what);
            ui_toast(msg);
        } else if (b->speaker == BTCTL_SPK_NONE && prev.speaker != BTCTL_SPK_NONE) {
            ui_toast(LV_SYMBOL_BLUETOOTH "  Enceinte déconnectée");
        }
    }
    prev = *b;
    have_prev = true;
    scan_refresh();
}
