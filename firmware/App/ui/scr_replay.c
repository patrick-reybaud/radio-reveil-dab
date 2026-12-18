/* Replay : émissions d'une journée sur la station en cours, et épisodes passés d'une émission.
 * Appui sur une ligne = écouter ; la touche à droite montre les autres épisodes. */
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "stations.h"
#include "ui_priv.h"

#define ROW_H 64
#define TIME_W 76
#define EP_W 56              /* touche des épisodes */
#define DAY_W 250

replay_status_t ui_rp;

/* Les deux écrans ont la même liste ; seul l'en-tête change */
typedef struct {
    bool show;
    lv_obj_t *title, *list, *foot;
    uint32_t number, seq;    /* liste affichée, et son état */
    int rows;
    uint32_t playing;        /* émission en cours d'écoute, surlignée */
} view_t;
static view_t v_day, v_show = {.show = true};

static lv_obj_t *lbl_day, *btn_older, *btn_newer;
static int day;
static uint16_t cat_sid;     /* station du catalogue : celle qu'on écoute en ouvrant l'écran */
static char cat_label[49];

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
    replay_play(&it, cat_label);
    ui_show(UI_SCR_RADIO);
}

static void episodes_cb(lv_event_t *e)
{
    replay_item_t it;
    if (!replay_item((int)(uintptr_t)lv_event_get_user_data(e), &it))
        return;
    replay_open_show(&it);
    ui_show(UI_SCR_REPLAY_SHOW);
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

static void add_row(view_t *v, int i, const replay_item_t *it)
{
    const int w = UI_W - 2 * UI_PAD;
    bool cur = it->id == v->playing;
    lv_obj_t *row = lv_obj_create(v->list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | UI_FLAG_CLICK_ZONE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(row, UI_COL_BTN_PR, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(row, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

    char buf[96], dur[16];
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
    char buf[128];
    const char *text = "", *action = NULL;
    switch (l->state) {
    case REPLAY_LIST_LOADING:
        text = l->count ? "Chargement de la suite…" : v->show ? "Chargement des épisodes…" : "Chargement du programme…";
        break;
    case REPLAY_LIST_FAILED:
        text = l->error;
        action = LV_SYMBOL_REFRESH "  Réessayer";
        break;
    case REPLAY_LIST_READY:
        if (l->more)
            action = "Épisodes plus anciens";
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
    if (text[0])
        ui_label(v->foot, text, l->count ? &ui_font_16 : &ui_font_20, UI_COL_DIM);
    if (action) {
        lv_obj_t *b = ui_btn(v->foot, action, &ui_font_20, more_cb, NULL);
        lv_obj_set_size(b, 300, 56);
    }
}

static void refresh_view(view_t *v)
{
    replay_list_t l;
    replay_list(&l);
    if (l.show != v->show)
        return;
    if (v->show && l.show_name[0])
        ui_set_text(v->title, l.show_name);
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
    refresh_view(ui_current() == UI_SCR_REPLAY_SHOW ? &v_show : &v_day);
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
    lv_obj_set_width(v_day.title, UI_HEADER_RIGHT - UI_HEADER_TITLE_X - DAY_W - 2 * 64 - 12);
    ui_notif_slot(scr, bar, tools, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0, UI_HEADER_RIGHT - UI_HEADER_TITLE_X);

    btn_newer = ui_btn(tools, LV_SYMBOL_RIGHT, &ui_font_20, day_cb, (void *)(intptr_t)-1);
    lv_obj_set_size(btn_newer, 64, 48);
    lv_obj_align(btn_newer, LV_ALIGN_RIGHT_MID, 0, 0);
    lbl_day = ui_label(tools, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_day, DAY_W);
    lv_obj_set_style_text_align(lbl_day, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lbl_day, LV_ALIGN_RIGHT_MID, -64, 0);
    btn_older = ui_btn(tools, LV_SYMBOL_LEFT, &ui_font_20, day_cb, (void *)(intptr_t)1);
    lv_obj_set_size(btn_older, 64, 48);
    lv_obj_align(btn_older, LV_ALIGN_RIGHT_MID, -64 - DAY_W, 0);

    v_day.list = make_list(scr);
    return scr;
}

lv_obj_t *scr_replay_show_create(void)
{
    lv_obj_t *scr = ui_screen_create();
    v_show.title = ui_header(scr, "", UI_SCR_REPLAY);
    v_show.list = make_list(scr);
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
    /* au retour des épisodes : même journée, au même endroit, la liste est gardée */
    set_day(day);
}

void scr_replay_show_enter(void)
{
    ui_set_text(v_show.title, "");
}

/* ---------------------------------------------------------------- notifications */

void ui_replay_tick(void)
{
    static uint32_t end_seq, fail_seq;
    replay_get(&ui_rp);
    if (ui_rp.fail_seq != fail_seq) {
        fail_seq = ui_rp.fail_seq;
        ui_toast(ui_rp.error);
    } else if (ui_rp.end_seq != end_seq) {
        end_seq = ui_rp.end_seq;
        ui_toast("Émission terminée, retour au direct");
    }
}
