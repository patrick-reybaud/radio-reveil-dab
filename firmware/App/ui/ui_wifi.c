/* Wi-Fi : onglet des réglages et fenêtre du choix du réseau.
 *
 * C'est ici, et seulement ici, que se règle le réseau de la maison : recherche des réseaux à
 * portée, choix dans la liste (ou nom saisi pour un réseau qui ne s'annonce pas), mot de passe au
 * clavier tactile. Le modem l'essaie aussitôt et l'écran dit ce qu'il en est. Le même réseau sert
 * au replay et à la mise à jour sans fil.
 *
 * L'onglet donne aussi l'adresse de la page de configuration du poste, où se déposent la clé Radio
 * France et les musiques du réveil, en clair et en QR code : l'afficher demande au modem de l'ouvrir
 * (wifictl_web).
 */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "sons.h"
#include "ui_priv.h"

wifictl_status_t ui_wf;

/* Onglet */
static lv_obj_t *lbl_name, *lbl_state, *btn_choose, *btn_test, *btn_forget, *lbl_forget, *lbl_key;
static lv_obj_t *lbl_web, *lbl_web_hint;
/* QR code : « http:// » et une adresse IPv4 tiennent toujours en 25 modules de côté. 7 pixels par module
 * (0,75 mm sur cette dalle, 19 mm en tout) et le bord clair que demande la norme, réduit à 2 modules. */
#define QR_PX 7
#define QR_EDGE (2 * QR_PX)
#define QR_BOX (25 * QR_PX + 2 * QR_EDGE)
static lv_obj_t *qr_box, *qr;
static char qr_url[32];    /* celle qui est dessinée */
/* Page de configuration : demandée au modem à l'affichage de l'onglet, puis chaque minute */
#define WEB_ASK_MS 60000
static uint32_t web_asked, tab_seen;
static uint32_t forget_armed;       /* premier appui sur « Oublier » : tick, 0 sinon */
#define FORGET_CONFIRM_MS 5000

/* Fenêtre */
static lv_obj_t *win;               /* contenu de la fenêtre, NULL si fermée */
static lv_obj_t *list, *lbl_scan, *btn_scan, *btn_other;
static lv_obj_t *job_box, *lbl_job, *lbl_job_hint, *btn_retry, *btn_back;
static uint32_t list_sig = UINT32_MAX;
static bool to_update;              /* ouverte depuis la mise à jour : y revenir */
static bool flow;                   /* réglage en cours : cette fenêtre ou son clavier est à l'écran */
static void open_window(void);
static uint32_t done_at;            /* réseau rejoint : fermeture un peu après */
static char pick_ssid[WIFICTL_SSID_MAX + 1];
static bool pick_secure;
static wifictl_ap_t aps[WIFICTL_FOUND_MAX];

static void show(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void enable(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_state(o, LV_STATE_DISABLED);
    else
        lv_obj_add_state(o, LV_STATE_DISABLED);
}

static bool job_running(void)
{
    return ui_wf.job == WIFICTL_JOB_SENDING || ui_wf.job == WIFICTL_JOB_JOINING;
}

/* ---------------------------------------------------------------- saisie et connexion */

static void ask_password(void);

static void join(const char *pass)
{
    /* le modem quitte le réseau en cours : une écoute en replay s'arrête proprement */
    if (replay_active())
        replay_stop();
    wifictl_join(pick_ssid, pass);
    wifictl_get(&ui_wf);
    open_window();
}

static void pass_cb(const char *text, void *user)
{
    (void)user;
    if (text)
        join(text);
    else
        open_window();               /* croix du clavier : retour à la liste */
}

static void ask_password(void)
{
    char title[80];
    snprintf(title, sizeof title, "Mot de passe de « %s »", pick_ssid);
    ui_kbd_cfg_t cfg = {
        .title = title,
        .hint = pick_secure ? "Majuscules, minuscules et signes comptent. 8 caractères au moins."
                            : "Laissez vide si ce réseau n'a pas de mot de passe.",
        .min_len = pick_secure ? 8 : 0,
        .max_len = WIFICTL_PASS_MAX,
        .password = true,
    };
    ui_kbd_open(&cfg, pass_cb, NULL);
}

static void name_cb(const char *text, void *user)
{
    (void)user;
    if (!text) {
        open_window();
        return;
    }
    snprintf(pick_ssid, sizeof pick_ssid, "%s", text);
    pick_secure = false;             /* on ne sait pas : le mot de passe peut rester vide */
    ask_password();
}

static void other_cb(lv_event_t *e)
{
    (void)e;
    ui_kbd_cfg_t cfg = {
        .title = "Nom du réseau Wi-Fi",
        .hint = "Pour un réseau qui ne s'annonce pas. Le nom exact, majuscules comprises.",
        .min_len = 1,
        .max_len = WIFICTL_SSID_MAX,
    };
    ui_kbd_open(&cfg, name_cb, NULL);
}

static void pick_cb(lv_event_t *e)
{
    const wifictl_ap_t *ap = lv_event_get_user_data(e);
    snprintf(pick_ssid, sizeof pick_ssid, "%s", ap->ssid);
    pick_secure = ap->secure;
    if (pick_secure)
        ask_password();
    else
        join("");
}

static void scan_cb(lv_event_t *e)
{
    (void)e;
    wifictl_scan();
}

static void retry_cb(lv_event_t *e)
{
    (void)e;
    wifictl_job_clear();
    ask_password();
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    wifictl_job_clear();
    wifictl_get(&ui_wf);
    open_window();
}

/* ---------------------------------------------------------------- fenêtre */

static const char *level_text(int rssi)
{
    return rssi >= -60 ? "fort" : rssi >= -75 ? "moyen" : "faible";
}

/* Un doigt est-il posé sur l'écran ? */
static bool touching(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED)
            return true;
    return false;
}

static void list_rebuild(void)
{
    static wifictl_ap_t now[WIFICTL_FOUND_MAX];
    int n = wifictl_found_list(now, WIFICTL_FOUND_MAX);
    /* Reconstruire seulement si la liste a changé, et pas sous le doigt : les réseaux arrivent un à
     * un, un appui en cours sur une ligne ne doit pas être perdu */
    uint32_t sig = (uint32_t)n + (ui_wf.scanning ? 1000u : 0u);
    for (int i = 0; i < n; i++)
        sig = sig * 31u + (uint32_t)strlen(now[i].ssid) * 7u + (uint8_t)now[i].ssid[0] + (uint8_t)now[i].rssi;
    if (sig == list_sig || touching())
        return;
    memcpy(aps, now, sizeof aps);
    list_sig = sig;
    lv_obj_clean(list);
    if (!n) {
        lv_obj_t *l = ui_label(list, ui_wf.scanning ? "Recherche des réseaux à portée…"
                                     : ui_wf.scan_failed ? "La recherche n'a rien donné. Réessayez."
                                                         : "Aucun réseau à portée.",
                               &ui_font_20, UI_COL_FAINT);
        lv_obj_set_style_pad_top(l, 24, 0);
        return;
    }
    for (int i = 0; i < n; i++) {
        bool mine = !strcmp(aps[i].ssid, ui_wf.ssid);
        lv_obj_t *row = ui_btn(list, NULL, NULL, pick_cb, &aps[i]);
        lv_obj_set_size(row, LV_PCT(100), 60);
        lv_obj_set_style_pad_hor(row, 20, 0);
        lv_obj_t *l = ui_label(row, LV_SYMBOL_WIFI, &ui_font_20,
                               aps[i].rssi >= -60 ? UI_COL_GREEN : aps[i].rssi >= -75 ? UI_COL_TEXT : UI_COL_FAINT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        l = ui_label(row, aps[i].ssid, &ui_font_20, mine ? UI_COL_ACCENT : UI_COL_TEXT);
        lv_obj_set_width(l, UI_CONTENT_W - 330);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 44, 0);
        char buf[64];
        snprintf(buf, sizeof buf, "%s%s%s", mine ? "enregistré  ·  " : "", level_text(aps[i].rssi),
                 aps[i].secure ? "  " UI_SYM_LOCK : "  ·  ouvert");
        l = ui_label(row, buf, &ui_font_16, UI_COL_DIM);
        lv_obj_align(l, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

static void win_refresh(void)
{
    char buf[160];
    bool job = ui_wf.job != WIFICTL_JOB_NONE;
    show(job_box, job);
    show(list, !job);
    show(lbl_scan, !job);
    show(btn_scan, !job);
    show(btn_other, !job);
    if (!job) {
        list_rebuild();
        if (ui_wf.scanning)
            snprintf(buf, sizeof buf, "Recherche en cours…");
        else if (ui_wf.found)
            snprintf(buf, sizeof buf, "Touchez votre réseau pour donner son mot de passe.");
        else
            buf[0] = 0;
        ui_set_text(lbl_scan, buf);
        enable(btn_scan, !ui_wf.scanning);
        return;
    }
    const char *name = pick_ssid[0] ? pick_ssid : ui_wf.ssid;
    bool failed = ui_wf.job == WIFICTL_JOB_FAILED;
    show(btn_retry, failed && pick_ssid[0]);
    show(btn_back, failed);
    switch (ui_wf.job) {
    case WIFICTL_JOB_SENDING:
        snprintf(buf, sizeof buf, "Envoi au module Wi-Fi…");
        ui_set_text(lbl_job_hint, "");
        break;
    case WIFICTL_JOB_JOINING:
        snprintf(buf, sizeof buf, "Connexion à « %s »…", name);
        ui_set_text(lbl_job_hint, "Le module essaie le réseau : cela prend jusqu'à une demi-minute.");
        break;
    case WIFICTL_JOB_OK:
        snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Relié à « %s »%s%s", name, ui_wf.ip[0] ? "\nadresse " : "", ui_wf.ip);
        ui_set_text(lbl_job_hint, "Ce réseau servira au replay et à la mise à jour sans fil.");
        break;
    default:
        snprintf(buf, sizeof buf, "%s", ui_wf.job_error ? ui_wf.job_error : "Échec.");
        ui_set_text(lbl_job_hint, "Le réseau reste enregistré dans le module ; rien d'autre n'a changé.");
        break;
    }
    ui_set_text(lbl_job, buf);
    lv_obj_set_style_text_color(lbl_job, failed ? UI_COL_RED : ui_wf.job == WIFICTL_JOB_OK ? UI_COL_GREEN : UI_COL_TEXT, 0);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    /* Croix : fin du réglage. On revient à la mise à jour si l'on en venait. Fermée par autre chose
     * (clavier qui s'ouvre, réveil, délai) : rien à faire ici. */
    if (ui_modal_closed_by_user()) {
        bool back = to_update;
        to_update = false;
        flow = false;
        wifictl_job_clear();
        if (back)
            ui_maj_open();
    }
}

bool ui_wifi_shown(void)
{
    return win != NULL;
}

void ui_wifi_open(bool back_to_update)
{
    to_update = back_to_update;
    /* le compte rendu d'un essai précédent, resté sans fenêtre pour l'afficher, n'a plus cours */
    wifictl_job_clear();
    wifictl_get(&ui_wf);
    open_window();
}

/* Essai du réseau enregistré : la fenêtre s'ouvre sur son déroulement */
static void open_test(void)
{
    to_update = false;
    pick_ssid[0] = 0;
    wifictl_job_clear();
    wifictl_test();
    wifictl_get(&ui_wf);
    open_window();
}

static void open_window(void)
{
    flow = true;
    win = ui_modal_open("Réseau Wi-Fi");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);
    done_at = 0;
    list_sig = UINT32_MAX;

    list = lv_obj_create(win);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, UI_CONTENT_W, UI_CONTENT_H - 72);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_style_bg_color(list, UI_COL_ACCENT, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(list, 6, LV_PART_SCROLLBAR);

    lbl_scan = ui_label(win, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_scan, UI_CONTENT_W - 2 * 200 - 24);
    lv_label_set_long_mode(lbl_scan, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_scan, LV_ALIGN_BOTTOM_LEFT, 0, -8);
    btn_other = ui_btn(win, "Autre réseau…", &ui_font_20, other_cb, NULL);
    lv_obj_set_size(btn_other, 200, 56);
    lv_obj_align(btn_other, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    btn_scan = ui_btn(win, LV_SYMBOL_REFRESH "  Rechercher", &ui_font_20, scan_cb, NULL);
    lv_obj_set_size(btn_scan, 200, 56);
    lv_obj_align(btn_scan, LV_ALIGN_BOTTOM_RIGHT, -212, 0);

    job_box = lv_obj_create(win);
    lv_obj_remove_style_all(job_box);
    lv_obj_set_size(job_box, UI_CONTENT_W, UI_CONTENT_H);
    lv_obj_remove_flag(job_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lbl_job = ui_label(job_box, "", &ui_font_28, UI_COL_TEXT);
    lv_obj_set_width(lbl_job, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_job, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(lbl_job, 10, 0);
    lv_obj_set_pos(lbl_job, 0, 48);
    lbl_job_hint = ui_label(job_box, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_job_hint, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_job_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_job_hint, 0, 160);
    btn_retry = ui_btn(job_box, "Ressaisir le mot de passe", &ui_font_20, retry_cb, NULL);
    lv_obj_set_size(btn_retry, 320, 60);
    lv_obj_align(btn_retry, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    btn_back = ui_btn(job_box, "Choisir un autre réseau", &ui_font_20, back_cb, NULL);
    lv_obj_set_size(btn_back, 320, 60);
    lv_obj_align(btn_back, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    /* Une recherche à chaque ouverture, sauf pendant un essai de connexion ou son compte rendu */
    if (ui_wf.job == WIFICTL_JOB_NONE && !ui_wf.scanning) {
        pick_ssid[0] = 0;
        wifictl_scan();
        wifictl_get(&ui_wf);
    }
    win_refresh();
}

/* ---------------------------------------------------------------- onglet des réglages */

static void choose_cb(lv_event_t *e)
{
    (void)e;
    ui_wifi_open(false);
}

static void test_cb(lv_event_t *e)
{
    (void)e;
    open_test();
}

/* Oublier le réseau : deux appuis, le second dans les 5 s */
static void forget_cb(lv_event_t *e)
{
    (void)e;
    if (forget_armed && lv_tick_elaps(forget_armed) < FORGET_CONFIRM_MS) {
        forget_armed = 0;
        if (replay_active())
            replay_stop();
        wifictl_forget();
        ui_toast("Réseau Wi-Fi oublié");
    } else {
        forget_armed = lv_tick_get() | 1u;
    }
}

void ui_wifi_build_tab(lv_obj_t *tab, int32_t row_w)
{
    lv_obj_t *l = ui_label(tab, "Réseau de la maison", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 0, 0);
    lbl_name = ui_label(tab, "", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_width(lbl_name, row_w);
    lv_label_set_long_mode(lbl_name, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_name, 0, 24);
    lbl_state = ui_label(tab, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_state, row_w);
    lv_label_set_long_mode(lbl_state, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_state, 0, 64);

    btn_choose = ui_btn(tab, LV_SYMBOL_WIFI "  Choisir un réseau", &ui_font_20, choose_cb, NULL);
    int32_t side_w = (row_w - 252 - 2 * 12) / 2;
    lv_obj_set_size(btn_choose, 252, 48);
    lv_obj_set_pos(btn_choose, 0, 92);
    btn_test = ui_btn(tab, "Essayer", &ui_font_20, test_cb, NULL);
    lv_obj_set_size(btn_test, side_w, 48);
    lv_obj_set_pos(btn_test, 252 + 12, 92);
    btn_forget = ui_btn(tab, "", &ui_font_20, forget_cb, NULL);
    lbl_forget = lv_obj_get_child(btn_forget, 0);
    lv_obj_set_size(btn_forget, side_w, 48);
    lv_obj_set_pos(btn_forget, 252 + 2 * 12 + side_w, 92);

    /* Page de configuration : son adresse, à ouvrir depuis un appareil du même réseau, et à droite la
     * même en QR code */
    int32_t text_w = row_w - QR_BOX - 16;
    l = ui_label(tab, "Page de configuration", &ui_font_16, UI_COL_DIM);
    lv_obj_set_pos(l, 0, 160);
    lbl_web = ui_label(tab, "", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_width(lbl_web, text_w);
    lv_label_set_long_mode(lbl_web, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_web, 0, 182);
    lbl_web_hint = ui_label(tab, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_web_hint, text_w);
    lv_label_set_long_mode(lbl_web_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(lbl_web_hint, 0, 222);

    lbl_key = ui_label(tab, "", &ui_font_16, UI_COL_TEXT);
    lv_obj_set_width(lbl_key, text_w);
    lv_label_set_long_mode(lbl_key, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_key, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    qr_box = lv_obj_create(tab);
    lv_obj_remove_style_all(qr_box);
    lv_obj_set_size(qr_box, QR_BOX, QR_BOX);
    lv_obj_align(qr_box, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_remove_flag(qr_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(qr_box, UI_COL_TEXT, 0);
    lv_obj_set_style_bg_opa(qr_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(qr_box, 8, 0);
    qr = lv_qrcode_create(qr_box);
    lv_qrcode_set_size(qr, 25 * QR_PX);
    lv_qrcode_set_dark_color(qr, UI_COL_BG);
    lv_qrcode_set_light_color(qr, UI_COL_TEXT);
    lv_obj_center(qr);
    lv_obj_add_flag(qr_box, LV_OBJ_FLAG_HIDDEN);
    qr_url[0] = 0;
}

/* Montre l'adresse en QR code, ou le retire (NULL). Redessiné seulement si elle a changé. */
static void qr_show(const char *url)
{
    if (url && strcmp(url, qr_url)) {
        snprintf(qr_url, sizeof qr_url, "%s", url);
        if (lv_qrcode_update(qr, url, (uint32_t)strlen(url)) != LV_RESULT_OK)
            url = NULL, qr_url[0] = 0;
    }
    ui_set_hidden(qr_box, !url);
}

/* Lignes de la page de configuration. L'afficher la fait ouvrir par le modem, qui allume son Wi-Fi
 * pour cela ; la demande est redite chaque minute tant que l'onglet est à l'écran, et le modem
 * garde la page un quart d'heure après la dernière. */
static void web_refresh(const wifictl_status_t *w, bool ready)
{
    char buf[200], name[SON_NAME_MAX];
    uint8_t pct;
    lv_color_t col = UI_COL_DIM;
    bool page = false;
    /* onglet resté hors de l'écran un moment : c'est un nouvel affichage */
    if (!tab_seen || lv_tick_elaps(tab_seen) > 3000)
        web_asked = 0;
    tab_seen = lv_tick_get() | 1u;
    bool can = ready && w->ssid[0] && w->web_supported;
    if (can && (!web_asked || lv_tick_elaps(web_asked) > WEB_ASK_MS)) {
        wifictl_web();
        web_asked = lv_tick_get() | 1u;
    }
    if (!ready || !w->ssid[0]) {
        ui_set_text(lbl_web, "—");
        buf[0] = 0;
    } else if (!w->web_supported) {
        ui_set_text(lbl_web, w->asking ? "…" : "Module à mettre à jour");
        snprintf(buf, sizeof buf, "La page de configuration arrive avec la version 0.13.0 du module (onglet Infos).");
    } else if (w->net == WIFICTL_NET_ON && w->ip[0]) {
        snprintf(buf, sizeof buf, "http://%s", w->ip);
        ui_set_text(lbl_web, buf);
        qr_show(buf);
        page = true;
        col = UI_COL_ACCENT;
        if (sons_rx_progress(name, sizeof name, &pct))
            snprintf(buf, sizeof buf, "Réception de « %s » : %u %%", name, pct);
        else if (!sons_ready())
            snprintf(buf, sizeof buf, "Visez le carré avec l'appareil photo d'un téléphone relié au même Wi-Fi. "
                                      "Pas de musiques : la mémoire externe du poste ne répond pas.");
        else
            snprintf(buf, sizeof buf, "Visez le carré avec l'appareil photo d'un téléphone relié au même Wi-Fi, "
                                      "ou tapez cette adresse. Musiques du réveil : %d sur %d.",
                     sons_count(), SONS_MAX);
    } else if (w->net == WIFICTL_NET_FAILED) {
        ui_set_text(lbl_web, "Réseau injoignable");
        snprintf(buf, sizeof buf, "La page s'ouvrira dès que le poste aura rejoint le réseau.");
    } else {
        ui_set_text(lbl_web, "Connexion au réseau…");
        snprintf(buf, sizeof buf, "Le Wi-Fi s'allume pour ouvrir la page : son adresse s'affichera ici.");
    }
    if (!page)
        qr_show(NULL);
    ui_set_text_color(lbl_web, col);
    ui_set_text(lbl_web_hint, buf);
}

void ui_wifi_refresh_tab(void)
{
    const wifictl_status_t *w = &ui_wf;
    char buf[160];
    bool ready = w->modem && w->supported;
    lv_color_t col = UI_COL_DIM;
    if (!w->modem) {
        ui_set_text(lbl_name, "Module Wi-Fi absent");
        snprintf(buf, sizeof buf, "Le poste ne communique pas avec son module.");
    } else if (!w->supported) {
        ui_set_text(lbl_name, w->asking ? "…" : "Module à mettre à jour");
        snprintf(buf, sizeof buf, w->asking ? "" : "Ce module ne sait pas encore régler le Wi-Fi d'ici : installez sa "
                                                   "version 0.7.0 (onglet Infos, Mise à jour sans fil).");
    } else if (!w->ssid[0]) {
        ui_set_text(lbl_name, "Aucun réseau réglé");
        snprintf(buf, sizeof buf, "Sans réseau, pas de replay ni de mise à jour sans fil.");
    } else {
        ui_set_text(lbl_name, w->ssid);
        if (job_running()) {
            snprintf(buf, sizeof buf, "Connexion en cours…");
        } else if (w->net == WIFICTL_NET_ON) {
            snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Relié  ·  adresse %s", w->ip);
            col = UI_COL_GREEN;
        } else if (w->net == WIFICTL_NET_FAILED) {
            snprintf(buf, sizeof buf, "Injoignable au dernier essai.");
            col = UI_COL_RED;
        } else {
            snprintf(buf, sizeof buf, "Enregistré. Le Wi-Fi ne s'allume que quand il sert.");
        }
    }
    ui_set_text_color(lbl_name, ready && w->ssid[0] ? UI_COL_ACCENT : UI_COL_DIM);
    ui_set_text(lbl_state, buf);
    ui_set_text_color(lbl_state, col);

    if (forget_armed && lv_tick_elaps(forget_armed) >= FORGET_CONFIRM_MS)
        forget_armed = 0;
    ui_set_text(lbl_forget, forget_armed ? "Confirmer ?" : "Oublier");
    ui_set_bg_color(btn_forget, forget_armed ? UI_COL_RED : UI_COL_BTN);
    enable(btn_choose, ready);
    enable(btn_test, ready && w->ssid[0] && !job_running());
    enable(btn_forget, ready && w->ssid[0] && !job_running());

    if (!ready)
        buf[0] = 0;
    else
        snprintf(buf, sizeof buf, UI_SYM_KEY "  Clé Radio France : %s",
                 w->rf_key ? "enregistrée" : "absente, pas de replay. Elle se colle dans cette page.");
    ui_set_text(lbl_key, buf);
    ui_set_text_color(lbl_key, w->rf_key ? UI_COL_DIM : UI_COL_ACCENT);
    web_refresh(w, ready);
}

/* ---------------------------------------------------------------- suivi */

/* Un fichier de l'utilisateur vient d'arriver dans le poste : on le dit, quel que soit l'écran */
static void sons_news(void)
{
    static uint32_t gen;
    static uint8_t had;
    static bool known;          /* faux au premier passage : les fichiers déjà là ne sont pas une nouvelle */
    if (known && gen == sons_generation())
        return;
    gen = sons_generation();
    uint8_t have = 0;
    son_info_t info;
    for (int i = 0; i < SONS_MAX; i++) {
        if (!sons_get(i, &info))
            continue;
        have |= (uint8_t)(1u << i);
        if (known && !(had >> i & 1u)) {
            char buf[96];
            snprintf(buf, sizeof buf, LV_SYMBOL_AUDIO "  « %s » ajouté aux sonneries", info.name);
            ui_toast(buf);
        }
    }
    had = have;
    known = true;
}

void ui_wifi_tick(void)
{
    wifictl_get(&ui_wf);
    sons_news();
    /* Ni la fenêtre ni son clavier : le poste les a fermés (réveil, délai). Le réglage s'arrête là ;
     * si l'on venait de la mise à jour, son mode tourne encore et elle le dira. */
    if (flow && !win && !ui_kbd_shown()) {
        flow = false;
        if (to_update)
            ui_maj_left();
        to_update = false;
    }
    if (!win)
        return;
    if (job_running()) {
        /* un essai de connexion dure une demi-minute : la fenêtre ne se referme pas faute de
         * toucher, et l'écran reste éclairé */
        lv_display_trigger_activity(NULL);
        app_user_activity();
    }
    win_refresh();
    /* Réseau rejoint : la fenêtre se referme d'elle-même, et rend la main à la mise à jour */
    if (ui_wf.job == WIFICTL_JOB_OK) {
        if (!done_at)
            done_at = lv_tick_get() | 1u;
        if (lv_tick_elaps(done_at) > 2500) {
            bool back = to_update;
            to_update = false;
            flow = false;
            wifictl_job_clear();
            win = NULL;          /* fermeture voulue : le rappel de suppression n'a rien à faire */
            ui_modal_close();
            if (back)
                ui_maj_open();
            else
                ui_toast(LV_SYMBOL_WIFI "  Wi-Fi relié");
        }
    } else {
        done_at = 0;
    }
}
