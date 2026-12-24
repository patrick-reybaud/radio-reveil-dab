/* Replay : émissions d'une journée sur la station en cours, épisodes passés d'une émission,
 * émissions trouvées par une recherche de mots dans leur titre, et émissions favorites.
 * Appui sur une ligne = écouter ; la touche à droite montre les autres épisodes. Dans une
 * recherche ou dans les favoris, l'appui sur une émission montre ses épisodes. La touche
 * « Favori » de l'écran des épisodes range l'émission dans les favoris, ou l'en retire. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "stations.h"
#include "ui_priv.h"

#define ROW_H 64
#define TIME_W 76
#define EP_W 56              /* touche des épisodes */
#define DAY_W 192            /* « Dimanche 30 août » : 188 points */
#define ARROW_W 52           /* flèches du jour */
#define SEARCH_W 52          /* touche de la recherche, et celle des favoris */
#define FAV_W 136            /* touche « Favori » de l'écran des épisodes */

replay_status_t ui_rp;

/* Les trois écrans ont la même liste ; seul l'en-tête change */
typedef struct {
    bool show, find;
    lv_obj_t *title, *list, *foot;
    uint32_t number, seq;    /* liste affichée, et son état */
    int rows;
    uint32_t playing;        /* émission en cours d'écoute, surlignée */
} view_t;
static view_t v_day, v_show = {.show = true}, v_find = {.find = true};

static lv_obj_t *lbl_day, *btn_older, *btn_newer, *btn_search, *btn_fav, *favs_list;
static char find_query[REPLAY_QUERY_MAX];    /* mots de la dernière recherche */
static int day;
static uint16_t cat_sid;     /* station du catalogue : celle qu'on écoute en ouvrant l'écran */
static char cat_label[49];
/* Station de l'émission dont on regarde les épisodes : celle du catalogue, ou celle où une
 * émission favorite a été trouvée (elle s'ouvre depuis n'importe quelle station) */
static char show_station[REPLAY_STATION_MAX];

/* ---------------------------------------------------------------- textes */

void ui_replay_day_text(char *buf, size_t n, uint32_t utc, bool with_time)
{
    struct tm t;
    clock_local(utc, &t);
    char when[16] = "";
    if (with_time)
        snprintf(when, sizeof when, " à %02d:%02d", t.tm_hour, t.tm_min);
    if (utc >= replay_day_start(0))
        snprintf(buf, n, "aujourd'hui%s", when);
    else if (utc >= replay_day_start(1))
        snprintf(buf, n, "hier%s", when);
    else
        snprintf(buf, n, "%s %d %s%s", ui_day_long[t.tm_wday], t.tm_mday, ui_month_short[t.tm_mon], when);
}

static void duration_text(char *buf, size_t n, uint32_t s)
{
    if (!s)
        buf[0] = 0;
    else if (s < 3600)
        snprintf(buf, n, "%u min", (unsigned)((s + 30) / 60 ? (s + 30) / 60 : 1));
    else
        snprintf(buf, n, "%u h %02u", (unsigned)(s / 3600), (unsigned)(s % 3600 / 60));
}

bool ui_replay_offered(void)
{
    return ui_bt.modem && ui_rs.sid && replay_has_catalog(ui_rs.sid, ui_rs.label);
}

/* ---------------------------------------------------------------- actions */

static void row_cb(lv_event_t *e)
{
    replay_item_t it;
    if (!replay_item((int)(uintptr_t)lv_event_get_user_data(e), &it))
        return;
    replay_play(&it, ui_current() == UI_SCR_REPLAY_SHOW ? show_station : cat_label);
    ui_show(UI_SCR_RADIO);
}

static void episodes_cb(lv_event_t *e)
{
    replay_item_t it;
    if (!replay_item((int)(uintptr_t)lv_event_get_user_data(e), &it))
        return;
    snprintf(show_station, sizeof show_station, "%s", cat_label);
    replay_open_show(&it);
    ui_show(UI_SCR_REPLAY_SHOW);
}

/* ---------------------------------------------------------------- favoris */

/* Touche « Favori » des épisodes : visible dès que le modem a donné l'adresse de l'émission (un
 * module d'avant la 0.7.1 ne la donne pas), ambre si l'émission est dans les favoris */
static void fav_show(const replay_list_t *l)
{
    bool known = l->show_url[0] != 0, fav = known && replay_fav_is(l->show_url);
    /* appelée à chaque rafraîchissement : ne rien toucher quand rien ne change, LVGL redessinerait
     * la touche, et l'écran entier avec elle, vingt fois par seconde */
    if (known == lv_obj_has_flag(btn_fav, LV_OBJ_FLAG_HIDDEN)) {
        if (known)
            lv_obj_remove_flag(btn_fav, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(btn_fav, LV_OBJ_FLAG_HIDDEN);
    }
    if (fav != lv_obj_has_state(btn_fav, LV_STATE_CHECKED)) {
        if (fav)
            lv_obj_add_state(btn_fav, LV_STATE_CHECKED);
        else
            lv_obj_remove_state(btn_fav, LV_STATE_CHECKED);
    }
}

static void fav_cb(lv_event_t *e)
{
    (void)e;
    replay_list_t l;
    replay_list(&l);
    if (!l.show || !l.show_url[0])
        return;
    if (replay_fav_is(l.show_url)) {
        replay_fav_remove(l.show_url);
        ui_toast("Retirée des favoris");
    } else if (replay_fav_add(l.show_name[0] ? l.show_name : "Émission sans titre", show_station, l.show_url)) {
        ui_toast("Ajoutée aux favoris");
    } else {
        ui_toast("Favoris pleins : retirez-en une d'abord");
    }
    fav_show(&l);
}

static void fav_row_cb(lv_event_t *e)
{
    replay_fav_t f;
    if (!replay_fav_get((int)(uintptr_t)lv_event_get_user_data(e), &f))
        return;
    snprintf(show_station, sizeof show_station, "%s", f.station);
    replay_open_fav(&f);
    ui_show(UI_SCR_REPLAY_SHOW);
}

static void favs_cb(lv_event_t *e)
{
    (void)e;
    ui_show(UI_SCR_REPLAY_FAVS);
}

/* ---------------------------------------------------------------- recherche */

void ui_replay_find_show(const char *query)
{
    snprintf(find_query, sizeof find_query, "%s", query);
    ui_show(UI_SCR_REPLAY_FIND);
}

static void search_done(const char *text, void *user)
{
    (void)user;
    if (text)
        ui_replay_find_show(text);
}

void ui_replay_search(void)
{
    char title[80];
    snprintf(title, sizeof title, "Rechercher sur %s", cat_label[0] ? cat_label : "la station");
    ui_kbd_cfg_t cfg = {
        .title = title,
        .hint = "Un ou plusieurs mots du titre de l'émission. Accents et majuscules sans importance.",
        .initial = find_query,
        .min_len = 2,
        .max_len = REPLAY_QUERY_MAX - 1,
    };
    ui_kbd_open(&cfg, search_done, NULL);
}

static void search_cb(lv_event_t *e)
{
    (void)e;
    ui_replay_search();
}

static void more_cb(lv_event_t *e)
{
    (void)e;
    replay_more();
    scr_replay_refresh();
}

static void set_day(int d)
{
    char buf[48];
    day = d < 0 ? 0 : d >= REPLAY_DAYS ? REPLAY_DAYS - 1 : d;
    replay_open_day(cat_sid, cat_label, day);
    ui_replay_day_text(buf, sizeof buf, replay_day_start(day), false);
    if (buf[0] >= 'a' && buf[0] <= 'z')
        buf[0] = (char)(buf[0] - 32);
    ui_set_text(lbl_day, buf);
    if (day == 0)
        lv_obj_add_state(btn_newer, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(btn_newer, LV_STATE_DISABLED);
    if (day == REPLAY_DAYS - 1)
        lv_obj_add_state(btn_older, LV_STATE_DISABLED);
    else
        lv_obj_remove_state(btn_older, LV_STATE_DISABLED);
}

static void day_cb(lv_event_t *e)
{
    set_day(day + (int)(intptr_t)lv_event_get_user_data(e));
    scr_replay_refresh();
}

/* ---------------------------------------------------------------- liste */

static lv_obj_t *one_line(lv_obj_t *row, const char *text, const lv_font_t *font, lv_color_t col, int x, int y, int w)
{
    lv_obj_t *l = ui_label(row, text, font, col);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(font));
    lv_obj_set_pos(l, x, y);
    return l;
}

/* Rangée d'une liste, sensible au toucher */
static lv_obj_t *make_row(lv_obj_t *list, lv_event_cb_t cb, int i)
{
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_CLICK_ZONE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(row, UI_COL_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    return row;
}

static void add_row(view_t *v, int i, const replay_item_t *it)
{
    const int w = UI_W - 2 * UI_PAD;
    bool cur = it->id == v->playing;
    lv_obj_t *row = make_row(v->list, v->find ? episodes_cb : row_cb, i);

    char buf[96], dur[16];
    if (v->find) {
        /* une émission : son titre, et la flèche vers ses épisodes */
        lv_obj_t *t = one_line(row, it->title, &ui_font_20, UI_COL_TEXT, 16, 0, w - 80);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 16, 0);
        lv_obj_t *a = ui_label(row, LV_SYMBOL_RIGHT, &ui_font_20, UI_COL_DIM);
        lv_obj_align(a, LV_ALIGN_RIGHT_MID, -20, 0);
        return;
    }
    lv_color_t main_col = cur ? UI_COL_ACCENT : UI_COL_TEXT;
    duration_text(dur, sizeof dur, it->dur_s);
    if (v->show) {
        /* épisodes : le titre, puis la date */
        one_line(row, it->title, &ui_font_20, main_col, 16, 8, w - 32);
        ui_replay_day_text(buf, sizeof buf, it->start, true);
        size_t n = strlen(buf);
        snprintf(buf + n, sizeof buf - n, "%s%s", dur[0] ? "  ·  " : "", dur);
        one_line(row, buf, &ui_font_16, UI_COL_DIM, 16, 36, w - 32);
        return;
    }
    struct tm t;
    clock_local(it->start, &t);
    snprintf(buf, sizeof buf, "%02d:%02d", t.tm_hour, t.tm_min);
    lv_obj_t *l = ui_label(row, buf, &ui_font_20, UI_COL_ACCENT);
    lv_obj_set_pos(l, 8, 8);
    l = ui_label(row, dur, &ui_font_16, UI_COL_DIM);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, -(EP_W + 20), 0);
    const int text_w = w - 8 - TIME_W - 80 - EP_W - 20;
    const char *show = it->show[0] ? it->show : it->title;
    one_line(row, show, &ui_font_20, main_col, 8 + TIME_W, 8, text_w);
    if (it->show[0])
        one_line(row, it->title, &ui_font_16, UI_COL_DIM, 8 + TIME_W, 36, text_w);
    if (it->has_show) {
        lv_obj_t *b = ui_btn(row, LV_SYMBOL_LIST, &ui_font_20, episodes_cb, (void *)(uintptr_t)i);
        lv_obj_set_size(b, EP_W, 48);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, -8, 0);
    }
}

/* Bas de liste : attente, échec et nouvel essai, suite, ou ce qui n'est pas proposé */
static void build_foot(view_t *v, const replay_list_t *l)
{
    if (v->foot)
        lv_obj_delete(v->foot);
    v->foot = lv_obj_create(v->list);
    lv_obj_remove_style_all(v->foot);
    lv_obj_set_size(v->foot, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_remove_flag(v->foot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(v->foot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(v->foot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(v->foot, l->count ? 16 : 120, 0);
    lv_obj_set_style_pad_row(v->foot, 16, 0);
    char buf[224];
    const char *text = "", *action = NULL;
    switch (l->state) {
    case REPLAY_LIST_LOADING:
        if (v->find) {
            /* le modem lit la liste des émissions de la station avant de pouvoir y chercher */
            if (l->scanned)
                snprintf(buf, sizeof buf, "Recherche en cours : %u émissions passées en revue…", l->scanned);
            else
                snprintf(buf, sizeof buf, "Recherche dans les émissions de %s…\nLa première demande dix à trente secondes.",
                         cat_label[0] ? cat_label : "la station");
            text = buf;
            break;
        }
        text = l->count ? "Chargement de la suite…" : v->show ? "Chargement des épisodes…" : "Chargement du programme…";
        break;
    case REPLAY_LIST_FAILED:
        text = l->error;
        action = LV_SYMBOL_REFRESH "  Réessayer";
        break;
    case REPLAY_LIST_READY:
        if (v->find) {
            if (!l->count)
                text = "Aucune émission ne porte ces mots dans son titre.";
            else if (l->truncated)
                text = "Seules les premières sont affichées : ajoutez un mot pour préciser.";
            break;
        }
        if (l->more)
            action = "Épisodes plus anciens";
        if (v->show && l->hidden) {
            /* Radio France garde beaucoup d'émissions pour son application : sans ce compte, une liste
             * d'un seul épisode a l'air d'une panne. La touche, dessous, va chercher plus loin. */
            if (l->count)
                snprintf(buf, sizeof buf, "Radio France ne propose à la réécoute que %u des %u diffusions parcourues.",
                         l->count, l->count + l->hidden);
            else
                snprintf(buf, sizeof buf, "Radio France ne propose à la réécoute aucune des %u diffusions parcourues.",
                         l->hidden);
            text = buf;
        } else if (l->more)
            ;
        else if (!l->count)
            text = v->show ? "Aucun épisode proposé à la réécoute." : "Aucune émission à réécouter ce jour-là.";
        else if (!v->show && day == 0)
            text = "Les émissions apparaissent un peu après leur diffusion.";
        else if (!v->show && l->hidden) {
            snprintf(buf, sizeof buf, l->hidden > 1 ? "%u autres diffusions ne sont pas proposées à la réécoute par Radio France."
                                                    : "%u autre diffusion n'est pas proposée à la réécoute par Radio France.",
                     l->hidden);
            text = buf;
        }
        break;
    default:
        break;
    }
    if (text[0]) {
        lv_obj_t *t = ui_label(v->foot, text, l->count ? &ui_font_16 : &ui_font_20, UI_COL_DIM);
        lv_obj_set_width(t, LV_PCT(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(t, 8, 0);
    }
    if (action) {
        lv_obj_t *b = ui_btn(v->foot, action, &ui_font_20, more_cb, NULL);
        lv_obj_set_size(b, 300, 56);
    }
}

static void refresh_view(view_t *v)
{
    replay_list_t l;
    replay_list(&l);
    if (l.show != v->show || l.find != v->find)
        return;
    if (v->show && l.show_name[0])
        ui_set_text(v->title, l.show_name);
    if (v->show)
        fav_show(&l);
    uint32_t playing = ui_rp.state != REPLAY_OFF ? ui_rp.item.id : 0;
    if (l.list != v->number || playing != v->playing || l.count < v->rows) {
        /* autre liste : tout refaire */
        int32_t y = l.list == v->number ? lv_obj_get_scroll_y(v->list) : 0;
        v->number = l.list;
        v->playing = playing;
        v->foot = NULL;
        v->rows = 0;
        v->seq = l.seq - 1;
        lv_obj_clean(v->list);
        if (!y)
            lv_obj_scroll_to_y(v->list, 0, LV_ANIM_OFF);
    }
    if (l.seq == v->seq)
        return;
    v->seq = l.seq;
    replay_item_t it;
    for (; v->rows < l.count && replay_item(v->rows, &it); v->rows++)
        add_row(v, v->rows, &it);
    build_foot(v, &l);
}

void scr_replay_refresh(void)
{
    ui_scr_t s = ui_current();
    refresh_view(s == UI_SCR_REPLAY_SHOW ? &v_show : s == UI_SCR_REPLAY_FIND ? &v_find : &v_day);
}

/* ---------------------------------------------------------------- écrans */

/* Titre d'un bandeau partagé avec des touches : une seule ligne, coupée par « … » si elle est trop
 * longue (sans hauteur fixée, le libellé passerait à la ligne et déborderait du bandeau) */
static void title_one_line(lv_obj_t *title, int32_t w)
{
    lv_obj_set_size(title, w, lv_font_get_line_height(&ui_font_28));
}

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

lv_obj_t *scr_replay_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    v_day.title = ui_header(scr, "Replay", UI_SCR_RADIO);

    /* Titre et choix du jour groupés : une notification les remplace ensemble */
    lv_obj_t *bar = lv_obj_get_parent(v_day.title);
    lv_obj_t *tools = lv_obj_create(bar);
    lv_obj_remove_style_all(tools);
    lv_obj_set_size(tools, UI_HEADER_RIGHT - UI_HEADER_TITLE_X, UI_HEADER_H);
    lv_obj_set_pos(tools, UI_HEADER_TITLE_X, 0);
    lv_obj_remove_flag(tools, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_parent(v_day.title, tools);
    lv_obj_align(v_day.title, LV_ALIGN_LEFT_MID, 0, 0);
    /* 276 points : « FRANCE MUSIQUE », le plus long des noms nationaux, en fait 270 */
    title_one_line(v_day.title, UI_HEADER_RIGHT - UI_HEADER_TITLE_X - DAY_W - 2 * ARROW_W - 2 * (SEARCH_W + 8) - 12);
    ui_notif_slot(scr, bar, tools, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);

    btn_newer = ui_btn(tools, LV_SYMBOL_RIGHT, &ui_font_20, day_cb, (void *)(intptr_t)-1);
    lv_obj_set_size(btn_newer, ARROW_W, 48);
    lv_obj_align(btn_newer, LV_ALIGN_RIGHT_MID, 0, 0);
    lbl_day = ui_label(tools, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_day, DAY_W);
    lv_obj_set_style_text_align(lbl_day, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lbl_day, LV_ALIGN_RIGHT_MID, -ARROW_W, 0);
    btn_older = ui_btn(tools, LV_SYMBOL_LEFT, &ui_font_20, day_cb, (void *)(intptr_t)1);
    lv_obj_set_size(btn_older, ARROW_W, 48);
    lv_obj_align(btn_older, LV_ALIGN_RIGHT_MID, -ARROW_W - DAY_W, 0);
    /* Recherche par mots dans les émissions de la station */
    btn_search = ui_btn(tools, UI_SYM_SEARCH, &ui_font_20, search_cb, NULL);
    lv_obj_set_size(btn_search, SEARCH_W, 48);
    lv_obj_align(btn_search, LV_ALIGN_RIGHT_MID, -2 * ARROW_W - DAY_W - 8, 0);
    /* Émissions favorites, de toutes les stations */
    lv_obj_t *b = ui_btn(tools, UI_SYM_STAR, &ui_font_20, favs_cb, NULL);
    lv_obj_set_size(b, SEARCH_W, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -2 * ARROW_W - DAY_W - 8 - SEARCH_W - 8, 0);

    v_day.list = make_list(scr);
    return scr;
}

lv_obj_t *scr_replay_show_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    /* la croix ramène d'où l'on vient : la journée, les émissions trouvées par une recherche, ou
     * les favoris */
    v_show.title = ui_header(scr, "", UI_SCR_PREVIOUS);
    /* « Favori » à droite du titre, qui lui laisse la place, comme les notifications */
    const int32_t title_w = UI_HEADER_RIGHT - UI_HEADER_TITLE_X - FAV_W - 12;
    title_one_line(v_show.title, title_w);
    ui_header_notif_width(v_show.title, title_w);
    btn_fav = ui_btn(lv_obj_get_parent(v_show.title), UI_SYM_STAR "  Favori", &ui_font_20, fav_cb, NULL);
    ui_btn_set_checked_style(btn_fav);
    lv_obj_set_size(btn_fav, FAV_W, 48);
    lv_obj_align(btn_fav, LV_ALIGN_LEFT_MID, UI_HEADER_RIGHT - FAV_W, 0);
    lv_obj_add_flag(btn_fav, LV_OBJ_FLAG_HIDDEN);
    v_show.list = make_list(scr);
    return scr;
}

lv_obj_t *scr_replay_favs_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    ui_header(scr, "Émissions favorites", UI_SCR_REPLAY);
    favs_list = make_list(scr);
    return scr;
}

lv_obj_t *scr_replay_find_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    v_find.title = ui_header(scr, "", UI_SCR_REPLAY);
    /* Titre et touche groupés : une notification les remplace ensemble */
    lv_obj_t *bar = lv_obj_get_parent(v_find.title);
    lv_obj_t *tools = lv_obj_create(bar);
    lv_obj_remove_style_all(tools);
    lv_obj_set_size(tools, UI_HEADER_RIGHT - UI_HEADER_TITLE_X, UI_HEADER_H);
    lv_obj_set_pos(tools, UI_HEADER_TITLE_X, 0);
    lv_obj_remove_flag(tools, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_parent(v_find.title, tools);
    lv_obj_align(v_find.title, LV_ALIGN_LEFT_MID, 0, 0);
    title_one_line(v_find.title, UI_HEADER_RIGHT - UI_HEADER_TITLE_X - 260);
    ui_notif_slot(scr, bar, tools, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);
    lv_obj_t *b = ui_btn(tools, UI_SYM_SEARCH "  Autres mots", &ui_font_20, search_cb, NULL);
    lv_obj_set_size(b, 240, 48);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    v_find.list = make_list(scr);
    return scr;
}

void scr_replay_enter(void)
{
    if (ui_rs.sid && replay_has_catalog(ui_rs.sid, ui_rs.label) && ui_rs.sid != cat_sid) {
        cat_sid = ui_rs.sid;
        snprintf(cat_label, sizeof cat_label, "%s", ui_rs.label);
        day = 0;
    }
    ui_set_text(v_day.title, cat_label[0] ? cat_label : "Replay");
    /* la recherche demande un module qui la connaît (version 0.7.0 ou plus) */
    if (ui_wf.supported)
        lv_obj_remove_flag(btn_search, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(btn_search, LV_OBJ_FLAG_HIDDEN);
    /* au retour des épisodes : même journée, au même endroit, la liste est gardée */
    set_day(day);
}

void scr_replay_find_enter(void)
{
    char buf[80];
    snprintf(buf, sizeof buf, "« %s »", find_query);
    ui_set_text(v_find.title, buf);
    /* au retour des épisodes : la même recherche, gardée */
    replay_open_find(cat_sid, cat_label, find_query);
}

void scr_replay_show_enter(void)
{
    ui_set_text(v_show.title, "");
    lv_obj_add_flag(btn_fav, LV_OBJ_FLAG_HIDDEN);    /* jusqu'à ce que l'adresse de l'émission soit connue */
}

void scr_replay_favs_enter(void)
{
    const int w = UI_W - 2 * UI_PAD;
    replay_fav_t f;
    lv_obj_clean(favs_list);
    lv_obj_scroll_to_y(favs_list, 0, LV_ANIM_OFF);
    int n = replay_fav_count();
    for (int i = 0; i < n && replay_fav_get(i, &f); i++) {
        /* le titre, la station où l'émission a été trouvée, et la flèche vers ses épisodes */
        lv_obj_t *row = make_row(favs_list, fav_row_cb, i);
        lv_obj_t *t = one_line(row, f.title, &ui_font_20, UI_COL_TEXT, 16, 0, w - 320);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 16, 0);
        lv_obj_t *st = one_line(row, f.station, &ui_font_16, UI_COL_DIM, 0, 0, 220);
        lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(st, LV_ALIGN_RIGHT_MID, -56, 0);
        lv_obj_t *a = ui_label(row, LV_SYMBOL_RIGHT, &ui_font_20, UI_COL_DIM);
        lv_obj_align(a, LV_ALIGN_RIGHT_MID, -20, 0);
    }
    if (!n) {
        lv_obj_t *t = ui_label(favs_list,
                               "Aucune émission favorite.\n"
                               "Ouvrez les épisodes d'une émission, puis touchez « Favori ».",
                               &ui_font_20, UI_COL_DIM);
        lv_obj_set_width(t, LV_PCT(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(t, 8, 0);
        lv_obj_set_style_pad_top(t, 120, 0);
    }
}

/* ---------------------------------------------------------------- notifications */

void ui_replay_tick(void)
{
    static uint32_t end_seq, fail_seq;
    replay_get(&ui_rp);
    if (ui_rp.fail_seq != fail_seq) {
        fail_seq = ui_rp.fail_seq;
        /* Radio allumée seulement : un réveil qui prépare ou joue une radio en ligne la redemande
         * de lui-même, puis sonne ; l'écran n'a pas à s'allumer en pleine nuit pour le dire. */
        if (app_mode() == APP_RADIO)
            ui_toast(ui_rp.error);
    } else if (ui_rp.end_seq != end_seq) {
        end_seq = ui_rp.end_seq;
        ui_toast("Émission terminée, retour au direct");
    }
}
