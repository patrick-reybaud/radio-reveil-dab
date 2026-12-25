/* Radios en ligne : les stations favorites, et celles que rend l'annuaire radio-browser.info pour
 * une recherche par nom ou pour « les plus écoutées ». Appui sur une ligne = écouter ; appui long =
 * la mémoriser sur une touche de présélection, comme dans la liste des stations DAB+ ; l'étoile à
 * droite range la station dans les favorites, ou l'en retire. Ce sont les favorites qu'un réveil
 * peut jouer. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "settings.h"
#include "ui_priv.h"

#define ROW_H 64
#define STAR_W 56            /* étoile d'une ligne */
#define TOOL_W 176           /* touches du bandeau */

static lv_obj_t *favs_list, *find_list, *find_title, *find_foot;
static char find_query[WEBRADIO_QUERY_MAX];      /* mots de la dernière recherche */
static bool find_top;                            /* l'écran des résultats montre les plus écoutées */
static uint32_t shown_list, shown_seq;
static int shown_rows;
/* Ce que montre chacune des deux listes : la station en cours d'écoute (surlignée) et l'état des
 * favoris (les étoiles). Une liste est refaite quand l'un des deux a changé, ici ou sur l'autre
 * écran ; chacune a donc les siens. */
static char favs_url[WEBRADIO_URL_MAX], find_url[WEBRADIO_URL_MAX];
static uint32_t favs_sum_shown, find_sum_shown;

static const char *playing_url(void)
{
    return ui_rp.state != REPLAY_OFF && ui_rp.live ? ui_rp.web.url : "";
}

/* Change dès qu'une favorite est ajoutée, retirée ou renommée, ou qu'une touche de présélection
 * change de radio en ligne (les lignes disent quelle touche garde leur station) */
static uint32_t favs_sum(void)
{
    webradio_t st;
    uint16_t uid;
    uint32_t sum = (uint32_t)webradio_fav_count() + webradio_preset_seq() * 131u;
    for (int i = 0; webradio_fav_get(i, &st, &uid); i++)
        sum = sum * 31u + uid;
    return sum;
}

void ui_web_station_text(char *buf, size_t n, const webradio_t *st)
{
    size_t k = 0;
    buf[0] = 0;
    if (st->country[0])
        k += (size_t)snprintf(buf + k, n - k, "%s  ·  ", st->country);
    k += (size_t)snprintf(buf + k, n - k, "%s", st->codec == 'A' ? "AAC" : "MP3");
    if (st->kbps && k < n)
        snprintf(buf + k, n - k, "  ·  %u kbit/s", st->kbps);
}

/* ---------------------------------------------------------------- actions */

static bool get(bool favs, int i, webradio_t *st)
{
    return favs ? webradio_fav_get(i, st, NULL) : webradio_item(i, st);
}

static void play_cb(lv_event_t *e)
{
    uintptr_t u = (uintptr_t)lv_event_get_user_data(e);
    webradio_t st;
    if (!get(u & 0x100, (int)(u & 0xFF), &st))
        return;
    if (!ui_web_usable())
        return;
    app_play_web(&st);
    ui_show(UI_SCR_RADIO);
}

/* Appui long : choisir la touche de présélection qui gardera cette station */
static void long_cb(lv_event_t *e)
{
    uintptr_t u = (uintptr_t)lv_event_get_user_data(e);
    webradio_t st;
    if (get(u & 0x100, (int)(u & 0xFF), &st))
        ui_preset_assign_web_popup(&st);
}

bool ui_web_fav_toggle(const webradio_t *st)
{
    uint16_t uid = webradio_fav_uid(st->url);
    if (!uid) {
        if (webradio_fav_add(st))
            ui_toast("Ajoutée aux radios favorites");
        else
            ui_toast("Favorites pleines : retirez-en une d'abord");
        return webradio_fav_uid(st->url) != 0;
    }
    /* Un réveil réglé sur cette station ne saurait plus quoi jouer : il passe à sa sonnerie, et on
     * le dit, plutôt que de le découvrir un matin */
    settings_t *s = settings_get();
    int alarms = 0;
    for (int i = 0; i < ALARMS_MAX; i++)
        if (s->alarms[i].source == ALARM_SRC_WEB && s->alarms[i].sid == uid) {
            s->alarms[i].source = ALARM_SRC_TONE;
            alarms++;
        }
    if (alarms)
        settings_save();
    webradio_fav_remove(st->url);
    ui_toast(alarms ? "Retirée des favorites : le réveil qui la jouait sonnera" : "Retirée des radios favorites");
    return false;
}

static void star_cb(lv_event_t *e)
{
    uintptr_t u = (uintptr_t)lv_event_get_user_data(e);
    webradio_t st;
    if (!get(u & 0x100, (int)(u & 0xFF), &st))
        return;
    bool fav = ui_web_fav_toggle(&st);
    lv_obj_t *b = lv_event_get_target_obj(e);
    if (fav)
        lv_obj_add_state(b, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(b, LV_STATE_CHECKED);
    /* la liste des favorites est refaite au prochain rafraîchissement ; celle des résultats garde
     * ses lignes, seule l'étoile change */
    if (!(u & 0x100))
        find_sum_shown = favs_sum();
}

/* ---------------------------------------------------------------- recherche */

static void find_show(const char *query, bool top)
{
    snprintf(find_query, sizeof find_query, "%s", query);
    find_top = top;
    ui_show(UI_SCR_WEB_FIND);
}

void ui_web_find_show(const char *query)
{
    find_show(query, false);
}

void ui_web_top_show(void)
{
    find_show("", true);
}

static void search_done(const char *text, void *user)
{
    (void)user;
    if (text)
        find_show(text, false);
}

/* Sans le module, ou avec un module d'avant la 0.11.0, l'annuaire ne répondrait jamais : on le dit
 * tout de suite */
bool ui_web_usable(void)
{
    if (webradio_supported())
        return true;
    ui_toast(ui_bt.modem ? webradio_error_text("OLD") : replay_error_text("MODEM"));
    return false;
}

static void search_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_web_usable())
        return;
    ui_kbd_cfg_t cfg = {
        .title = "Chercher une radio en ligne",
        .hint = "Le nom de la station, ou un morceau de son nom. Majuscules sans importance.",
        .initial = find_query,
        .min_len = 2,
        .max_len = WEBRADIO_QUERY_MAX - 1,
    };
    ui_kbd_open(&cfg, search_done, NULL);
}

static void top_cb(lv_event_t *e)
{
    (void)e;
    if (ui_web_usable())
        find_show("", true);
}

static void retry_cb(lv_event_t *e)
{
    (void)e;
    webradio_retry();
    scr_web_refresh();
}

/* ---------------------------------------------------------------- listes */

static lv_obj_t *one_line(lv_obj_t *row, const char *text, const lv_font_t *font, lv_color_t col, int x, int y, int w)
{
    lv_obj_t *l = ui_label(row, text, font, col);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(font));
    lv_obj_set_pos(l, x, y);
    return l;
}

static void add_row(lv_obj_t *list, bool favs, int i, const webradio_t *st)
{
    const int w = UI_W - 2 * UI_PAD;
    uintptr_t u = (uintptr_t)i | (favs ? 0x100u : 0u);
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_CLICK_ZONE | UI_FLAG_LONG_ACTION);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(row, UI_COL_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_add_event_cb(row, play_cb, LV_EVENT_SHORT_CLICKED, (void *)u);
    lv_obj_add_event_cb(row, long_cb, LV_EVENT_LONG_PRESSED, (void *)u);

    char sub[72];
    bool cur = !strcmp(st->url, playing_url());
    ui_web_station_text(sub, sizeof sub, st);
    /* la touche de présélection qui la garde, comme l'étoile numérotée de la liste du DAB+ */
    int key = webradio_preset_find(st->url);
    if (key >= 0 && key < UI_PRESETS) {
        size_t k = strlen(sub);
        snprintf(sub + k, sizeof sub - k, "  ·  touche %d", key + 1);
    }
    one_line(row, st->name, &ui_font_20, cur ? UI_COL_ACCENT : UI_COL_TEXT, 16, 8, w - 32 - STAR_W - 16);
    one_line(row, sub, &ui_font_16, UI_COL_DIM, 16, 36, w - 32 - STAR_W - 16);

    lv_obj_t *b = ui_btn(row, UI_SYM_STAR, &ui_font_20, star_cb, (void *)u);
    ui_btn_set_checked_style(b);
    lv_obj_set_size(b, STAR_W, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -8, 0);
    if (favs || webradio_fav_uid(st->url))
        lv_obj_add_state(b, LV_STATE_CHECKED);
}

static lv_obj_t *message(lv_obj_t *parent, const char *text, const lv_font_t *font)
{
    lv_obj_t *t = ui_label(parent, text, font, UI_COL_DIM);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(t, 8, 0);
    return t;
}

static void build_favs(void)
{
    webradio_t st;
    int32_t y = lv_obj_get_scroll_y(favs_list);
    lv_obj_clean(favs_list);
    int n = webradio_fav_count();
    for (int i = 0; i < n && webradio_fav_get(i, &st, NULL); i++)
        add_row(favs_list, true, i, &st);
    if (!n) {
        lv_obj_t *t = message(favs_list,
                              "Aucune radio favorite.\n"
                              "Cherchez une station par son nom, ou ouvrez les plus écoutées,\n"
                              "puis touchez son étoile : elle restera ici, et un réveil pourra la jouer.",
                              &ui_font_20);
        lv_obj_set_style_pad_top(t, 96, 0);
    }
    lv_obj_update_layout(favs_list);
    lv_obj_scroll_to_y(favs_list, n ? y : 0, LV_ANIM_OFF);
    favs_sum_shown = favs_sum();
    snprintf(favs_url, sizeof favs_url, "%s", playing_url());
}

/* Bas de la liste des résultats : attente, échec et nouvel essai, ou ce qui n'a pas été gardé */
static void build_foot(const webradio_list_t *l)
{
    if (find_foot)
        lv_obj_delete(find_foot);
    find_foot = lv_obj_create(find_list);
    lv_obj_remove_style_all(find_foot);
    lv_obj_set_size(find_foot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_remove_flag(find_foot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(find_foot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(find_foot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(find_foot, l->count ? 16 : 120, 0);
    lv_obj_set_style_pad_row(find_foot, 16, 0);
    char buf[200];
    const char *text = "";
    bool retry = false;
    switch (l->state) {
    case WEBRADIO_LIST_LOADING:
        text = l->count ? "Suite de la liste…" : "L'annuaire des radios est interrogé…\nQuelques secondes, le temps que le Wi-Fi s'allume.";
        break;
    case WEBRADIO_LIST_FAILED:
        text = l->error ? l->error : webradio_error_text("DIR");
        retry = true;
        break;
    case WEBRADIO_LIST_READY:
        if (!l->count && !l->hidden)
            text = "Aucune station ne porte ce nom dans l'annuaire.";
        else if (!l->count)
            text = "Les stations de ce nom émettent dans un format que le poste ne lit pas.";
        else if (l->truncated)
            text = l->top ? "Ce sont les premières : cherchez une station par son nom pour en trouver d'autres."
                          : "Seules les premières sont affichées : précisez le nom.";
        else if (l->hidden) {
            snprintf(buf, sizeof buf, l->hidden > 1 ? "%u autres stations émettent dans un format que le poste ne lit pas."
                                                    : "%u autre station émet dans un format que le poste ne lit pas.",
                     l->hidden);
            text = buf;
        }
        break;
    default:
        break;
    }
    if (text[0])
        message(find_foot, text, l->count ? &ui_font_16 : &ui_font_20);
    if (retry) {
        lv_obj_t *b = ui_btn(find_foot, LV_SYMBOL_REFRESH "  Réessayer", &ui_font_20, retry_cb, NULL);
        lv_obj_set_size(b, 300, 56);
    }
}

static void refresh_find(void)
{
    webradio_list_t l;
    webradio_list(&l);
    const char *playing = playing_url();
    if (l.list != shown_list || l.count < shown_rows || strcmp(playing, find_url) || favs_sum() != find_sum_shown) {
        /* autre demande, autre station en écoute, ou étoile changée depuis un autre écran : tout refaire */
        int32_t y = l.list == shown_list ? lv_obj_get_scroll_y(find_list) : 0;
        shown_list = l.list;
        shown_rows = 0;
        shown_seq = l.seq - 1;
        find_sum_shown = favs_sum();
        snprintf(find_url, sizeof find_url, "%s", playing);
        find_foot = NULL;
        lv_obj_clean(find_list);
        if (!y)
            lv_obj_scroll_to_y(find_list, 0, LV_ANIM_OFF);
    }
    if (l.seq == shown_seq)
        return;
    shown_seq = l.seq;
    webradio_t st;
    for (; shown_rows < l.count && webradio_item(shown_rows, &st); shown_rows++)
        add_row(find_list, false, shown_rows, &st);
    build_foot(&l);
}

void scr_web_refresh(void)
{
    if (ui_current() == UI_SCR_WEB_FIND)
        refresh_find();
    else if (favs_sum() != favs_sum_shown || strcmp(playing_url(), favs_url))
        build_favs();
}

/* ---------------------------------------------------------------- écrans */

static lv_obj_t *make_list(lv_obj_t *scr)
{
    lv_obj_t *list = lv_obj_create(scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, UI_W - 2 * UI_PAD, UI_H - UI_HEADER_H - 8);
    lv_obj_set_pos(list, UI_PAD, UI_HEADER_H + 4);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_style_bg_color(list, UI_COL_ACCENT, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(list, 6, LV_PART_SCROLLBAR);
    return list;
}

/* Titre et touches groupés dans le bandeau : une notification les remplace ensemble */
static lv_obj_t *header_tools(lv_obj_t *scr, lv_obj_t *title, int32_t title_w)
{
    lv_obj_t *bar = lv_obj_get_parent(title);
    lv_obj_t *tools = lv_obj_create(bar);
    lv_obj_remove_style_all(tools);
    lv_obj_set_size(tools, UI_HEADER_RIGHT - UI_HEADER_TITLE_X, UI_HEADER_H);
    lv_obj_set_pos(tools, UI_HEADER_TITLE_X, 0);
    lv_obj_remove_flag(tools, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_parent(title, tools);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);
    /* une seule ligne, coupée par « … » si elle est trop longue */
    lv_obj_set_size(title, title_w, lv_font_get_line_height(&ui_font_28));
    ui_notif_slot(scr, bar, tools, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);
    return tools;
}

lv_obj_t *scr_web_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    /* la croix ramène à la liste des stations DAB+, d'où l'on vient */
    lv_obj_t *title = ui_header(scr, "Radios en ligne", UI_SCR_STATIONS);
    lv_obj_t *tools = header_tools(scr, title, UI_HEADER_RIGHT - UI_HEADER_TITLE_X - 2 * (TOOL_W + 8) - 8);
    lv_obj_t *b = ui_btn(tools, UI_SYM_SEARCH "  Chercher", &ui_font_20, search_cb, NULL);
    lv_obj_set_size(b, TOOL_W, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    b = ui_btn(tools, UI_SYM_SIGNAL "  Populaires", &ui_font_20, top_cb, NULL);
    lv_obj_set_size(b, TOOL_W, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -(TOOL_W + 8), 0);
    favs_list = make_list(scr);
    return scr;
}

lv_obj_t *scr_web_find_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    find_title = ui_header(scr, "", UI_SCR_WEB);
    lv_obj_t *tools = header_tools(scr, find_title, UI_HEADER_RIGHT - UI_HEADER_TITLE_X - 248);
    lv_obj_t *b = ui_btn(tools, UI_SYM_SEARCH "  Autre nom", &ui_font_20, search_cb, NULL);
    lv_obj_set_size(b, 232, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    find_list = make_list(scr);
    return scr;
}

void scr_web_enter(void)
{
    lv_obj_scroll_to_y(favs_list, 0, LV_ANIM_OFF);
    build_favs();
}

void scr_web_find_enter(void)
{
    char buf[80];
    if (find_top)
        snprintf(buf, sizeof buf, "Les plus écoutées en France");
    else
        snprintf(buf, sizeof buf, "« %s »", find_query);
    ui_set_text(find_title, buf);
    /* au retour de l'écoute : la même liste, gardée un quart d'heure */
    if (find_top)
        webradio_open_top();
    else
        webradio_open_find(find_query);
}
