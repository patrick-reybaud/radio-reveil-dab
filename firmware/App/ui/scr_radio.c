/* Écran principal, radio allumée : heure, molette du volume (ui_volume.c), station, programme,
 * diaporama, différé (retour de 10 s, pause, avance de 10 s), présélections et commandes. En replay,
 * les mêmes sauts de 10 s (UI_JUMP_S).
 *
 * Une radio en ligne s'y présente exactement comme une station DAB+ : mêmes lignes aux mêmes places,
 * mêmes trois touches du différé, mêmes présélections, qui gardent l'une ou l'autre sorte de station.
 * Seul le bout de la ligne du différé diffère : « Replay » pour le DAB+ (quand la station a un
 * catalogue), « Favori » pour une radio en ligne. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "clock.h"
#include "settings.h"
#include "stations.h"
#include "ui_priv.h"

#define TOP_H 72
#define TOP_LEFT_W 484       /* jusqu'à l'indicateur de réception */
#define SLIDE_W 240
#define SLIDE_H 180
#define INFO_X (UI_PAD + SLIDE_W + 24 + 20)
#define INFO_W (UI_W - INFO_X - UI_PAD)
#define TS_Y 244             /* différé : dans la colonne d'infos, à droite de l'image */
#define TS_H 44
#define TS_RIGHT_W 136       /* « DIRECT » ou « Replay », au bout de la ligne */
#define TS_JUMP_W 66         /* −10 s et +10 s, de part et d'autre de la pause */
#define TS_PAUSE_W 52
#define TS_KEYS_X (UI_W - UI_PAD - TS_RIGHT_W - 8 - 2 * TS_JUMP_W - TS_PAUSE_W - 12)
#define TS_TEXT_W (TS_KEYS_X - 8 - INFO_X)   /* « • EN DIRECT » ou le retard, à gauche des trois touches */
#define RP_TIME_W 88         /* temps écoulé et durée, de part et d'autre du curseur du replay */
#define PRESET_Y 300
#define PRESET_H 76
#define PRESET_HEAD_H 26     /* en-tête des touches de stations : numéro */
#define COL_PRESET          lv_color_hex(0x221C10)
#define COL_PRESET_HEAD     lv_color_hex(0x33290F)
#define COL_PRESET_PR       lv_color_hex(0x4A3C1C)
#define COL_PRESET_HEAD_PR  lv_color_hex(0x5C4A1E)
#define DOCK_Y 386           /* barre des commandes : bandeau plus clair jusqu'en bas */
#define CMD_Y (DOCK_Y + 8)
#define CMD_H 78

static lv_obj_t *top_left, *lbl_clock, *lbl_date, *lbl_alarm, *timer_w, *bars[4];
static lv_obj_t *img_slide, *lbl_slide_ph, *pause_veil;
static lv_obj_t *lbl_station, *lbl_sub, *lbl_artist, *lbl_title, *lbl_dls;
static lv_obj_t *lbl_ts, *bar_ts, *btn_live;
static lv_obj_t *btn_preset[UI_PRESETS], *lbl_preset[UI_PRESETS];
static lv_obj_t *ico_preset_web[UI_PRESETS];     /* petit signe Wi-Fi : la touche garde une radio en ligne */
static char preset_shown[UI_PRESETS][WEBRADIO_NAME_MAX];    /* nom entier affiché sur chaque touche */
static lv_obj_t *btn_back, *btn_pause, *btn_fwd, *btn_rp_pause, *btn_timer, *lbl_timer, *btn_fx, *lbl_fx;
static lv_obj_t *dot_maj;    /* point ambre sur « Réglages » : une nouvelle version attend */
static lv_obj_t *lbl_bt;     /* icône Bluetooth du bandeau : téléphone ou enceinte connectés */
/* Écoute du téléphone : commandes de son lecteur à la place des présélections */
static lv_obj_t *bt_row, *ico_bt_play;
/* Émission en replay : déplacement et retour au direct à la place des présélections, position
 * dans l'émission à la place du différé */
static lv_obj_t *rp_row, *rp_title, *rp_slider, *rp_dur, *btn_replay;
/* Radio en ligne : « Favori », au bout de la ligne du différé, à la place de « Replay » */
static lv_obj_t *btn_web_fav;
static int32_t rp_target = -1;     /* curseur tenu : seconde visée, -1 sinon */
/* VIEW_WEB : une radio en ligne, que le lecteur du replay lit comme un flux sans fin. Elle se montre
 * et se commande comme le DAB+ (VIEW_RADIO), pas comme une émission en replay. */
typedef enum { VIEW_RADIO, VIEW_PHONE, VIEW_REPLAY, VIEW_WEB } view_t;
static view_t shown_view;

/* Ce qu'on entend : le téléphone passe devant le replay et la radio en ligne, qui passent devant le DAB+ */
static view_t view(void)
{
    if (ui_bt.phone_playing)
        return VIEW_PHONE;
    if (ui_rp.state == REPLAY_OFF)
        return VIEW_RADIO;
    return ui_rp.live ? VIEW_WEB : VIEW_REPLAY;
}

/* Ce qu'on entend est-il une radio en ligne ? */
static bool web_view(void)
{
    return view() == VIEW_WEB;
}

static lv_image_dsc_t slide_dsc;
static uint32_t shown_slide_seq = UINT32_MAX;
static uint16_t shown_sid = 0xFFFF;

static void preset_click_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    switch (app_preset_get(n, NULL, 0)) {
    case APP_PRESET_WEB:
        /* celle qu'on écoute déjà : la redemander couperait le son le temps de rouvrir le flux */
        if (web_view() && webradio_preset_find(ui_rp.web.url) == n)
            break;
        if (ui_web_usable())
            app_play_preset(n);
        break;
    case APP_PRESET_DAB:
        app_play_preset(n);
        break;
    default:
        ui_toast("Appui long pour mémoriser la station en cours");
        break;
    }
}

/* Appui long : la touche garde ce qu'on écoute, station DAB+ ou radio en ligne */
static void preset_long_cb(lv_event_t *e)
{
    int n = (int)(uintptr_t)lv_event_get_user_data(e);
    char msg[96];
    if (web_view()) {
        if (!app_preset_store_web(n, &ui_rp.web))
            return;
        snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", ui_rp.web.name, n + 1);
    } else {
        const station_t *st = stations_find(ui_rs.sid);
        if (!st) {
            ui_toast("Aucune station en écoute");
            return;
        }
        app_preset_store_station(n, st->sid);
        snprintf(msg, sizeof(msg), "%s " LV_SYMBOL_RIGHT " présélection %d", st->label, n + 1);
    }
    ui_toast(msg);
}

static void refresh_timeshift(void);

static void live_cb(lv_event_t *e)
{
    (void)e;
    if (web_view()) {
        webradio_shift(INT32_MAX);
        replay_get(&ui_rp);
        refresh_timeshift();
        return;
    }
    radio_go_live();
}

/* Grande police si chaque mot tient sur la largeur du bouton, sinon petite (« PROVENCE ») */
static const lv_font_t *preset_font(const char *text, int32_t width)
{
    char word[64];
    const char *p = text;
    while (*p) {
        size_t n = strcspn(p, " ");
        if (n >= sizeof word)
            n = sizeof word - 1;
        memcpy(word, p, n);
        word[n] = 0;
        if (lv_text_get_width(word, (uint32_t)n, &ui_font_20, 0) > width)
            return &ui_font_16;
        p += n;
        while (*p == ' ')
            p++;
    }
    return &ui_font_20;
}

/* Dix secondes en arrière, pour réécouter ce qu'on a mal entendu, ou en avant, pour y revenir */
static void jump_cb(lv_event_t *e)
{
    int32_t d = (int32_t)(intptr_t)lv_event_get_user_data(e);
    if (web_view()) {
        webradio_shift(d);      /* dans ce que le lecteur a gardé du flux */
        replay_get(&ui_rp);
        refresh_timeshift();
        return;
    }
    radio_seek(d);
}

static void fx_cb(lv_event_t *e)
{
    (void)e;
    ui_fx_open();
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    if (view() == VIEW_REPLAY || view() == VIEW_WEB) {
        replay_pause(ui_rp.state != REPLAY_PAUSED);
        replay_get(&ui_rp);
        refresh_timeshift();
        return;
    }
    if (ui_rs.paused)
        radio_resume();
    else
        radio_pause();
    ui_rs.paused = !ui_rs.paused;   /* retour visuel immédiat, confirmé au prochain état */
    refresh_timeshift();
}

/* Commandes du lecteur du téléphone (AVRCP) */
static void bt_player_cb(lv_event_t *e)
{
    const char *key = lv_event_get_user_data(e);
    if (!strcmp(key, "TOGGLE"))
        key = ui_bt.phone_playing ? "PAUSE" : "PLAY";
    btctl_player(key);
}

static void bt_radio_cb(lv_event_t *e)
{
    (void)e;
    btctl_phone_disconnect();
    ui_toast(UI_SYM_TOWER "  Retour à la radio");
}

/* Replay : recule ou avance du même pas que le direct */
static void rp_jump_cb(lv_event_t *e)
{
    int to = (int)ui_rp.pos_s + (int)(intptr_t)lv_event_get_user_data(e);
    replay_seek(to > 0 ? (uint32_t)to : 0);
    replay_get(&ui_rp);
    refresh_timeshift();
}

static void rp_slider_cb(lv_event_t *e)
{
    /* On se déplace au relâchement ; pendant le glissement, seul le temps visé s'affiche. Il est
     * gardé à part : le curseur lui-même reprend la position de lecture dès qu'on le lâche. */
    switch (lv_event_get_code(e)) {
    case LV_EVENT_VALUE_CHANGED:
        /* seulement sous le doigt : lv_slider_set_value() n'envoie pas cet événement. Un simple
         * toucher l'envoie au moment du relâchement, juste avant LV_EVENT_RELEASED. */
        rp_target = lv_slider_get_value(rp_slider);
        break;
    case LV_EVENT_RELEASED:
        if (rp_target >= 0)
            replay_seek((uint32_t)rp_target);
        rp_target = -1;
        replay_get(&ui_rp);
        break;
    default:                    /* LV_EVENT_PRESS_LOST */
        rp_target = -1;
        break;
    }
    refresh_timeshift();
}

static void rp_live_cb(lv_event_t *e)
{
    (void)e;
    replay_stop();
    replay_get(&ui_rp);
    ui_toast(UI_SYM_TOWER "  Retour au direct");
}

/* Autre émission */
static void rp_list_cb(lv_event_t *e)
{
    (void)e;
    ui_show(UI_SCR_REPLAY);
}

static void web_fav_cb(lv_event_t *e)
{
    (void)e;
    if (web_view())
        ui_web_fav_toggle(&ui_rp.web);
    refresh_timeshift();
}

static void nav_cb(lv_event_t *e)
{
    ui_show((ui_scr_t)(uintptr_t)lv_event_get_user_data(e));
}

static void timer_cb(lv_event_t *e)
{
    (void)e;
    ui_timer_popup();
}

/* Commande de la barre du bas : icône au-dessus du libellé, comme une barre d'outils, pour
 * ne pas ressembler aux touches des stations. Les deux libellés prennent la couleur du texte
 * du bouton (grisée quand il est désactivé). */
static lv_obj_t *cmd_button(lv_obj_t *scr, int i, const char *icon, const char *text,
                            lv_event_cb_t cb, void *ud)
{
    const int w = (UI_W - 2 * UI_PAD - 4 * 8) / 5;
    lv_obj_t *b = ui_btn(scr, NULL, NULL, cb, ud);
    lv_obj_set_size(b, w, CMD_H);
    lv_obj_set_pos(b, UI_PAD + i * (w + 8), CMD_Y);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 6, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, icon);
    lv_obj_set_style_text_font(l, &ui_font_20, 0);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &ui_font_16, 0);
    return b;
}

lv_obj_t *scr_radio_create(void)
{
    lv_obj_t *scr = ui_screen_create();

    /* Bandeau supérieur. À gauche, heure, date, réveil et minuteur : les notifications
     * prennent leur place le temps de s'afficher. */
    top_left = lv_obj_create(scr);
    lv_obj_remove_style_all(top_left);
    lv_obj_set_size(top_left, TOP_LEFT_W, TOP_H);
    lv_obj_remove_flag(top_left, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui_notif_slot(scr, scr, top_left, LV_ALIGN_TOP_LEFT, UI_PAD, (TOP_H - 40) / 2, TOP_LEFT_W - UI_PAD);
    lbl_clock = ui_label(top_left, "--:--", &ui_font_clock56, UI_COL_TEXT);
    lv_obj_set_pos(lbl_clock, UI_PAD, (TOP_H - 39) / 2);    /* 39 : hauteur de ui_font_clock56 */
    lbl_date = ui_label(top_left, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_date, 188, 26);
    lbl_alarm = ui_label(top_left, "", &ui_font_20, UI_COL_ACCENT);
    lv_obj_set_pos(lbl_alarm, 340, 26);    /* « 🔔 sam. 08:30 » : 137 px au plus, zone de 484 */
    /* Minuteur en marche : « − ⏱ 4:32 + » à la place de la date et du prochain réveil */
    timer_w = ui_timer_widget(top_left, &ui_font_20, 48);
    lv_obj_set_pos(timer_w, 184, 10);

    for (int i = 0; i < 4; i++) {
        bars[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(bars[i]);
        lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bars[i], 2, 0);
        lv_obj_set_size(bars[i], 7, 7 + i * 6);
        lv_obj_set_pos(bars[i], 500 + i * 11, 48 - 7 - i * 6);
    }
    lbl_bt = ui_label(scr, LV_SYMBOL_BLUETOOTH, &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_bt, 549, 26);
    lv_obj_add_flag(lbl_bt, LV_OBJ_FLAG_HIDDEN);
    /* Volume : la molette, à droite ; pendant qu'on la tourne, le niveau prend la place de l'heure */
    ui_volume_create(scr, top_left);

    lv_obj_t *line = lv_obj_create(scr);
    lv_obj_remove_style_all(line);
    lv_obj_set_style_bg_color(line, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_size(line, UI_W - 2 * UI_PAD, 1);
    lv_obj_set_pos(line, UI_PAD, TOP_H);

    /* Diaporama */
    lv_obj_t *frame = ui_panel(scr);
    lv_obj_set_style_pad_all(frame, 0, 0);
    lv_obj_set_style_clip_corner(frame, true, 0);
    lv_obj_set_size(frame, SLIDE_W + 24, SLIDE_H + 18);
    lv_obj_set_pos(frame, UI_PAD, TOP_H + 14);
    lbl_slide_ph = ui_label(frame, UI_SYM_MUSIC, &ui_font_36, UI_COL_FAINT);
    lv_obj_center(lbl_slide_ph);
    img_slide = lv_image_create(frame);
    lv_obj_set_size(img_slide, SLIDE_W + 24, SLIDE_H + 18);
    lv_image_set_inner_align(img_slide, LV_IMAGE_ALIGN_CENTER);
    lv_obj_center(img_slide);
    lv_obj_add_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
    /* En pause : l'image se voile et affiche clairement l'état */
    pause_veil = lv_obj_create(frame);
    lv_obj_remove_style_all(pause_veil);
    lv_obj_set_size(pause_veil, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(pause_veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pause_veil, LV_OPA_70, 0);
    lv_obj_remove_flag(pause_veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *pl = ui_label(pause_veil, LV_SYMBOL_PAUSE, &ui_font_36, UI_COL_ACCENT);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, -18);
    pl = ui_label(pause_veil, "EN PAUSE", &ui_font_28, UI_COL_ACCENT);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, 26);
    lv_obj_add_flag(pause_veil, LV_OBJ_FLAG_HIDDEN);

    /* Station et programme */
    lbl_station = ui_label(scr, "", &ui_font_36, UI_COL_TEXT);
    lv_obj_set_width(lbl_station, INFO_W);
    lv_label_set_long_mode(lbl_station, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_station, INFO_X, TOP_H + 10);
    lbl_sub = ui_label(scr, "", &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(lbl_sub, INFO_W);
    lv_label_set_long_mode(lbl_sub, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_sub, INFO_X, TOP_H + 56);
    lbl_artist = ui_label(scr, "", &ui_font_28, UI_COL_ACCENT);
    lv_obj_set_width(lbl_artist, INFO_W);
    lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_artist, INFO_X, TOP_H + 80);
    lbl_title = ui_label(scr, "", &ui_font_20, UI_COL_TEXT);
    lv_obj_set_width(lbl_title, INFO_W);
    lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(lbl_title, INFO_X, TOP_H + 114);
    lbl_dls = ui_label(scr, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(lbl_dls, INFO_W);
    lv_label_set_long_mode(lbl_dls, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_anim_duration(lbl_dls, 0, 0);
    lv_obj_set_pos(lbl_dls, INFO_X, TOP_H + 140);

    /* Différé : « • EN DIRECT », ou le retard et, dessous, où l'on en est dans ce qui est gardé ;
     * puis −10 s, pause et +10 s ; au bout, le retour au direct */
    lbl_ts = ui_label(scr, "", &ui_font_20, UI_COL_GREEN);
    lv_obj_set_pos(lbl_ts, INFO_X, TS_Y + 10);
    bar_ts = lv_bar_create(scr);
    lv_obj_set_size(bar_ts, TS_TEXT_W - 8, 6);
    lv_obj_set_pos(bar_ts, INFO_X, TS_Y + 34);
    lv_obj_set_style_bg_color(bar_ts, UI_COL_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar_ts, UI_COL_ACCENT, LV_PART_INDICATOR);
    btn_back = ui_btn(scr, UI_SYM_BACK10 " 10", &ui_font_20, jump_cb, (void *)(intptr_t)-UI_JUMP_S);
    lv_obj_set_size(btn_back, TS_JUMP_W, TS_H);
    lv_obj_set_pos(btn_back, TS_KEYS_X, TS_Y);
    lv_obj_set_style_pad_hor(btn_back, 0, 0);
    btn_pause = ui_btn(scr, LV_SYMBOL_PAUSE, &ui_font_20, pause_cb, NULL);
    lv_obj_set_size(btn_pause, TS_PAUSE_W, TS_H);
    lv_obj_set_pos(btn_pause, TS_KEYS_X + TS_JUMP_W + 6, TS_Y);
    btn_fwd = ui_btn(scr, "10 " UI_SYM_FWD10, &ui_font_20, jump_cb, (void *)(intptr_t)UI_JUMP_S);
    lv_obj_set_size(btn_fwd, TS_JUMP_W, TS_H);
    lv_obj_set_pos(btn_fwd, TS_KEYS_X + TS_JUMP_W + TS_PAUSE_W + 12, TS_Y);
    lv_obj_set_style_pad_hor(btn_fwd, 0, 0);
    btn_live = ui_btn(scr, "DIRECT " LV_SYMBOL_NEXT, &ui_font_20, live_cb, NULL);
    lv_obj_set_size(btn_live, TS_RIGHT_W, TS_H);
    lv_obj_set_pos(btn_live, UI_W - UI_PAD - TS_RIGHT_W, TS_Y);
    /* En direct, à la même place : les émissions déjà passées de cette station */
    btn_replay = ui_btn(scr, LV_SYMBOL_LIST "  Replay", &ui_font_20, nav_cb, (void *)UI_SCR_REPLAY);
    lv_obj_set_size(btn_replay, TS_RIGHT_W, TS_H);
    lv_obj_set_pos(btn_replay, UI_W - UI_PAD - TS_RIGHT_W, TS_Y);
    lv_obj_add_flag(btn_replay, LV_OBJ_FLAG_HIDDEN);
    /* Radio en ligne, à la même place encore : la ranger dans les favorites, ou l'en retirer */
    btn_web_fav = ui_btn(scr, UI_SYM_STAR "  Favori", &ui_font_20, web_fav_cb, NULL);
    ui_btn_set_checked_style(btn_web_fav);
    lv_obj_set_size(btn_web_fav, TS_RIGHT_W, TS_H);
    lv_obj_set_pos(btn_web_fav, UI_W - UI_PAD - TS_RIGHT_W, TS_Y);
    lv_obj_add_flag(btn_web_fav, LV_OBJ_FLAG_HIDDEN);

    /* Replay : titre sur deux lignes, et position dans l'émission */
    rp_title = ui_label(scr, "", &ui_font_20, UI_COL_TEXT);
    lv_label_set_long_mode(rp_title, LV_LABEL_LONG_DOT);
    lv_obj_set_size(rp_title, INFO_W, 2 * lv_font_get_line_height(&ui_font_20) + 4);
    lv_obj_set_pos(rp_title, INFO_X, TOP_H + 92);
    rp_slider = lv_slider_create(scr);
    ui_style_slider(rp_slider);
    /* la poignée dépasse la piste de UI_SLIDER_MARGIN à chaque bout : elle s'arrête au ras des temps */
    lv_obj_set_size(rp_slider, INFO_W - 2 * RP_TIME_W - 24, 10);
    lv_obj_set_pos(rp_slider, INFO_X + RP_TIME_W + 12, TS_Y + 17);
    lv_obj_add_event_cb(rp_slider, rp_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(rp_slider, rp_slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(rp_slider, rp_slider_cb, LV_EVENT_PRESS_LOST, NULL);
    rp_dur = ui_label(scr, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_width(rp_dur, RP_TIME_W - 16);
    lv_obj_set_style_text_align(rp_dur, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(rp_dur, UI_W - UI_PAD - RP_TIME_W + 16, TS_Y + 10);
    lv_obj_add_flag(rp_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rp_slider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rp_dur, LV_OBJ_FLAG_HIDDEN);

    /* Présélections */
    const int pw = (UI_W - 2 * UI_PAD - (UI_PRESETS - 1) * 8) / UI_PRESETS;
    for (int i = 0; i < UI_PRESETS; i++) {
        lv_obj_t *b = ui_btn(scr, NULL, NULL, NULL, NULL);
        lv_obj_set_size(b, pw, PRESET_H);
        lv_obj_set_pos(b, UI_PAD + i * (pw + 8), PRESET_Y);
        lv_obj_add_event_cb(b, preset_click_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)i);
        lv_obj_add_event_cb(b, preset_long_cb, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)i);
        lv_obj_set_style_border_color(b, UI_COL_ACCENT, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        /* Teinte chaude, propre aux stations, et en-tête plus foncé portant le numéro : fond en
         * deux tons (dégradé à arrêt franc), qui suit les coins arrondis */
        lv_obj_set_style_bg_color(b, COL_PRESET_HEAD, 0);
        lv_obj_set_style_bg_grad_color(b, COL_PRESET, 0);
        lv_obj_set_style_bg_color(b, COL_PRESET_HEAD_PR, LV_STATE_PRESSED);
        lv_obj_set_style_bg_grad_color(b, COL_PRESET_PR, LV_STATE_PRESSED);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_stop(b, PRESET_HEAD_H * 255 / PRESET_H, 0);
        lv_obj_set_style_bg_grad_stop(b, PRESET_HEAD_H * 255 / PRESET_H + 1, 0);
        char num[4];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *n = ui_label(b, num, &ui_font_20, UI_COL_ACCENT);
        lv_obj_align(n, LV_ALIGN_TOP_MID, 0, (PRESET_HEAD_H - lv_font_get_line_height(&ui_font_20)) / 2);
        /* Nom sur deux lignes si besoin : « FRANCE / CULTURE », centré sous l'en-tête */
        lbl_preset[i] = ui_label(b, "", &ui_font_20, UI_COL_TEXT);
        lv_obj_set_width(lbl_preset[i], pw - 8);
        lv_label_set_long_mode(lbl_preset[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(lbl_preset[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(lbl_preset[i], -2, 0);
        lv_obj_align(lbl_preset[i], LV_ALIGN_CENTER, 0, PRESET_HEAD_H / 2);
        /* Dans le coin de l'en-tête : la touche garde une radio en ligne (il lui faut le Wi-Fi) */
        ico_preset_web[i] = ui_label(b, LV_SYMBOL_WIFI, &ui_font_16, UI_COL_DIM);
        lv_obj_align(ico_preset_web[i], LV_ALIGN_TOP_RIGHT, -8, (PRESET_HEAD_H - lv_font_get_line_height(&ui_font_16)) / 2);
        lv_obj_add_flag(ico_preset_web[i], LV_OBJ_FLAG_HIDDEN);
        btn_preset[i] = b;
    }

    /* Écoute du téléphone : précédent, lecture/pause, suivant, et retour à la radio (le téléphone
     * est alors déconnecté). Même place et même hauteur que les présélections, qu'elle remplace. */
    bt_row = lv_obj_create(scr);
    lv_obj_remove_style_all(bt_row);
    lv_obj_set_size(bt_row, UI_W - 2 * UI_PAD, PRESET_H);
    lv_obj_set_pos(bt_row, UI_PAD, PRESET_Y);
    lv_obj_remove_flag(bt_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    static const struct { const char *sym, *key; } keys[] = {
        { LV_SYMBOL_PREV, "PREV" }, { LV_SYMBOL_PAUSE, "TOGGLE" }, { LV_SYMBOL_NEXT, "NEXT" },
    };
    const int kw = 116;
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = ui_btn(bt_row, keys[i].sym, &ui_font_28, bt_player_cb, (void *)keys[i].key);
        lv_obj_set_size(b, kw, PRESET_H);
        lv_obj_set_pos(b, i * (kw + 8), 0);
        if (i == 1)
            ico_bt_play = lv_obj_get_child(b, 0);
    }
    lv_obj_t *rb = ui_btn(bt_row, UI_SYM_TOWER "  Revenir à la radio", &ui_font_20, bt_radio_cb, NULL);
    lv_obj_set_size(rb, UI_W - 2 * UI_PAD - 3 * (kw + 8), PRESET_H);
    lv_obj_set_pos(rb, 3 * (kw + 8), 0);
    lv_obj_set_style_bg_color(rb, UI_COL_RED, 0);
    lv_obj_add_flag(bt_row, LV_OBJ_FLAG_HIDDEN);

    /* Replay : −10 s, pause, +10 s comme en direct, choix d'une autre émission, retour au direct.
     * Pour aller plus loin dans l'émission, le curseur de position. */
    rp_row = lv_obj_create(scr);
    lv_obj_remove_style_all(rp_row);
    lv_obj_set_size(rp_row, UI_W - 2 * UI_PAD, PRESET_H);
    lv_obj_set_pos(rp_row, UI_PAD, PRESET_Y);
    lv_obj_remove_flag(rp_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *jb = ui_btn(rp_row, UI_SYM_BACK10 "  10 s", &ui_font_20, rp_jump_cb, (void *)(intptr_t)-UI_JUMP_S);
    lv_obj_set_size(jb, 116, PRESET_H);
    btn_rp_pause = ui_btn(rp_row, LV_SYMBOL_PAUSE, &ui_font_28, pause_cb, NULL);
    lv_obj_set_size(btn_rp_pause, 84, PRESET_H);
    lv_obj_set_pos(btn_rp_pause, 124, 0);
    jb = ui_btn(rp_row, "10 s  " UI_SYM_FWD10, &ui_font_20, rp_jump_cb, (void *)(intptr_t)UI_JUMP_S);
    lv_obj_set_size(jb, 116, PRESET_H);
    lv_obj_set_pos(jb, 216, 0);
    jb = ui_btn(rp_row, LV_SYMBOL_LIST "  Émissions", &ui_font_20, rp_list_cb, NULL);
    lv_obj_set_size(jb, 176, PRESET_H);
    lv_obj_set_pos(jb, 340, 0);
    jb = ui_btn(rp_row, UI_SYM_TOWER "  Revenir au direct", &ui_font_20, rp_live_cb, NULL);
    lv_obj_set_size(jb, UI_W - 2 * UI_PAD - 524, PRESET_H);
    lv_obj_set_pos(jb, 524, 0);
    lv_obj_set_style_bg_color(jb, UI_COL_RED, 0);
    lv_obj_add_flag(rp_row, LV_OBJ_FLAG_HIDDEN);

    /* Commandes, sur leur propre bandeau séparé des présélections par un filet */
    lv_obj_t *dock = lv_obj_create(scr);
    lv_obj_remove_style_all(dock);
    lv_obj_set_size(dock, UI_W, UI_H - DOCK_Y);
    lv_obj_set_pos(dock, 0, DOCK_Y);
    lv_obj_set_style_bg_color(dock, UI_COL_PANEL, 0);
    lv_obj_set_style_bg_opa(dock, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(dock, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(dock, UI_COL_LINE, 0);
    lv_obj_set_style_border_width(dock, 1, 0);
    lv_obj_remove_flag(dock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* Effets ; stations ; réveils et minuteur côte à côte ; réglages */
    btn_fx = cmd_button(scr, 0, UI_SYM_FX, "Effets", fx_cb, NULL);
    lbl_fx = lv_obj_get_child(btn_fx, 1);
    cmd_button(scr, 1, LV_SYMBOL_LIST, "Stations", nav_cb, (void *)UI_SCR_STATIONS);
    cmd_button(scr, 2, LV_SYMBOL_BELL, "Réveils", nav_cb, (void *)UI_SCR_ALARMS);
    btn_timer = cmd_button(scr, 3, UI_SYM_TIMER, "Minuteur", timer_cb, NULL);
    lbl_timer = lv_obj_get_child(btn_timer, 1);
    lv_obj_t *set = cmd_button(scr, 4, LV_SYMBOL_SETTINGS, "Réglages", nav_cb, (void *)UI_SCR_SETTINGS);
    dot_maj = lv_obj_create(set);
    lv_obj_remove_style_all(dot_maj);
    lv_obj_add_flag(dot_maj, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(dot_maj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(dot_maj, 12, 12);
    lv_obj_set_style_radius(dot_maj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot_maj, UI_COL_ACCENT, 0);
    lv_obj_set_style_bg_opa(dot_maj, LV_OPA_COVER, 0);
    lv_obj_align(dot_maj, LV_ALIGN_TOP_MID, 22, 8);
    return scr;
}

static void refresh_slide(void)
{
    const uint16_t *px;
    uint16_t w, h;
    static int shown = -1;
    view_t v = view();
    if ((int)v != shown) {
        /* son du téléphone, replay ou radio en ligne : le cadre montre un symbole, l'image est celle du DAB+ */
        shown = (int)v;
        ui_set_text(lbl_slide_ph, v == VIEW_PHONE ? LV_SYMBOL_BLUETOOTH : v == VIEW_WEB ? LV_SYMBOL_WIFI
                                  : v == VIEW_REPLAY ? UI_SYM_REWIND : UI_SYM_MUSIC);
        shown_slide_seq = UINT32_MAX;
    }
    if (v != VIEW_RADIO) {
        ui_set_hidden(img_slide, true);
        ui_set_hidden(lbl_slide_ph, false);
        return;
    }
    if (ui_rs.slide_seq == shown_slide_seq && ui_rs.sid == shown_sid)
        return;
    shown_slide_seq = ui_rs.slide_seq;
    shown_sid = ui_rs.sid;
    if (ui_rs.state == RADIO_PLAYING && radio_get_slide(&px, &w, &h)) {
        lv_image_cache_drop(&slide_dsc);
        memset(&slide_dsc, 0, sizeof(slide_dsc));
        slide_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        slide_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        slide_dsc.header.w = w;
        slide_dsc.header.h = h;
        slide_dsc.header.stride = w * 2;
        slide_dsc.data = (const uint8_t *)px;
        slide_dsc.data_size = (uint32_t)w * h * 2;
        lv_image_set_src(img_slide, &slide_dsc);
        /* Mise à l'échelle pour tenir dans le cadre en gardant les proportions */
        uint32_t sx = (SLIDE_W + 24) * 256u / w, sy = (SLIDE_H + 18) * 256u / h;
        lv_image_set_pivot(img_slide, w / 2, h / 2);
        lv_image_set_scale(img_slide, sx < sy ? sx : sy);
        lv_obj_remove_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lbl_slide_ph, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(img_slide, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(lbl_slide_ph, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_signal(void)
{
    bool ok = ui_rs.state == RADIO_PLAYING;
    int level = !ok ? 0 : ui_rs.signal >= 85 ? 4 : ui_rs.signal >= 65 ? 3 : ui_rs.signal >= 40 ? 2 : 1;
    /* Radio en ligne : le module ne donne pas le niveau du Wi-Fi ; les barres disent seulement si le
     * flux arrive. Celles du DAB+ resté accordé dessous n'auraient rien à voir avec ce qu'on entend. */
    if (web_view())
        level = ui_rp.state == REPLAY_PLAYING || ui_rp.state == REPLAY_PAUSED ? 4 : 0;
    for (int i = 0; i < 4; i++) {
        lv_color_t c = i < level ? (level <= 1 ? UI_COL_RED : UI_COL_TEXT) : UI_COL_FAINT;
        ui_set_bg_color(bars[i], c);
    }
}

static void set_visible(lv_obj_t *o, bool on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        return;             /* déjà ainsi : pas de redessin */
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Écoute du téléphone ou d'un replay : les présélections cèdent la place à leurs commandes, et
 * les lignes d'information se réordonnent (provenance en petit en haut, titre en grand). Une radio
 * en ligne garde la disposition du DAB+. */
static void refresh_view(void)
{
    view_t v = view();
    ui_set_text(ico_bt_play, ui_bt.phone_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    if (v == shown_view)
        return;
    shown_view = v;
    bool bt = v == VIEW_PHONE, other = bt || v == VIEW_REPLAY;
    for (int i = 0; i < UI_PRESETS; i++)
        set_visible(btn_preset[i], !other);
    set_visible(bt_row, bt);
    set_visible(rp_row, v == VIEW_REPLAY);
    set_visible(rp_title, v == VIEW_REPLAY);
    lv_obj_set_y(lbl_sub, other ? TOP_H + 14 : TOP_H + 56);
    lv_obj_set_y(lbl_station, other ? TOP_H + 38 : TOP_H + 10);
    lv_obj_set_y(lbl_artist, bt ? TOP_H + 90 : TOP_H + 80);
    lv_obj_set_y(lbl_title, bt ? TOP_H + 128 : TOP_H + 114);
    ui_set_text_color(lbl_title, bt ? UI_COL_DIM : UI_COL_TEXT);
}

/* Icône du bandeau : grisée quand un appareil est seulement connecté, ambre quand du son passe */
static void refresh_bt(void)
{
    bool phone = ui_bt.phone, spk = ui_bt.speaker != BTCTL_SPK_NONE;
    ui_set_hidden(lbl_bt, !phone && !spk);
    if (!phone && !spk)
        return;
    bool live = ui_bt.phone_playing || ui_bt.speaker == BTCTL_SPK_ON;
    ui_set_text_color(lbl_bt, live ? UI_COL_ACCENT : UI_COL_DIM);
}

static void refresh_programme(void)
{
    const radio_status_t *r = &ui_rs;
    char buf[160];
    if (ui_bt.phone_playing) {
        /* Le son du téléphone remplace la radio. Le morceau passe au premier plan : titre en
         * grand, artiste, album ; le nom du téléphone, en petit, au-dessus. */
        const char *from = ui_bt.phone_name[0] ? ui_bt.phone_name : "Téléphone";
        if (ui_bt.speaker == BTCTL_SPK_ON)
            /* et il repart vers l'enceinte */
            snprintf(buf, sizeof(buf), LV_SYMBOL_BLUETOOTH "  %s  " LV_SYMBOL_RIGHT "  %s", from, ui_bt.speaker_name);
        else
            snprintf(buf, sizeof(buf), LV_SYMBOL_BLUETOOTH "  %s", from);
        ui_set_text(lbl_sub, buf);
        ui_set_text(lbl_station, ui_bt.title[0] ? ui_bt.title : "Son du téléphone");
        ui_set_text_color(lbl_artist, UI_COL_ACCENT);
        ui_set_text(lbl_artist, ui_bt.artist);
        ui_set_text(lbl_title, ui_bt.album);
        ui_set_text(lbl_dls, "");
        return;
    }
    if (web_view()) {
        /* Radio en ligne, aux places du DAB+ : le nom de la station en grand ; dessous, d'où elle
         * vient et son format (ou l'enceinte, comme pour le DAB+) ; puis le titre en cours, quand le
         * flux le donne */
        char fmt[48];
        ui_web_station_text(fmt, sizeof fmt, &ui_rp.web);
        if (ui_bt.speaker == BTCTL_SPK_ON)
            snprintf(buf, sizeof(buf), "Radio en ligne  ·  " LV_SYMBOL_BLUETOOTH " %s", ui_bt.speaker_name);
        else
            snprintf(buf, sizeof(buf), "Radio en ligne  ·  %s", fmt);
        ui_set_text(lbl_sub, buf);
        ui_set_text(lbl_station, ui_rp.item.show[0] ? ui_rp.item.show : ui_rp.web.name);
        if (ui_rp.state == REPLAY_STARTING) {
            /* comme « Accord… » pour le DAB+ */
            ui_set_text(lbl_artist, "Connexion…");
            ui_set_text_color(lbl_artist, UI_COL_DIM);
            ui_set_text(lbl_title, "");
            ui_set_text(lbl_dls, "");
            return;
        }
        ui_set_text_color(lbl_artist, UI_COL_ACCENT);
        /* « Artiste - Titre », l'usage des flux : chacun sur sa ligne, comme le DL Plus du DAB+.
         * Tout autre texte prend la place principale, comme un texte défilant sans DL Plus. */
        const char *sep = strstr(ui_rp.now, " - ");
        bool split = sep && sep != ui_rp.now && sep[3];
        if (split) {
            snprintf(buf, sizeof(buf), "%.*s", (int)(sep - ui_rp.now), ui_rp.now);
            ui_set_text(lbl_artist, buf);
            ui_set_text(lbl_title, sep + 3);
            ui_set_text(lbl_dls, "");
        } else {
            ui_set_text(lbl_artist, "");
            ui_set_text(lbl_title, "");
            ui_set_text(lbl_dls, ui_rp.now);
        }
        lv_obj_set_y(lbl_dls, split ? TOP_H + 176 : TOP_H + 100);
        ui_set_text_color(lbl_dls, split ? UI_COL_DIM : UI_COL_TEXT);
        return;
    }
    if (view() == VIEW_REPLAY) {
        const replay_item_t *it = &ui_rp.item;
        char when[48];
        ui_replay_day_text(when, sizeof(when), it->start, true);
        snprintf(buf, sizeof(buf), UI_SYM_REWIND "  %s  ·  %s%s%s", ui_rp.station[0] ? ui_rp.station : "Replay", when,
                 ui_bt.speaker == BTCTL_SPK_ON ? "  ·  " LV_SYMBOL_BLUETOOTH " " : "",
                 ui_bt.speaker == BTCTL_SPK_ON ? ui_bt.speaker_name : "");
        ui_set_text(lbl_sub, buf);
        ui_set_text(lbl_station, it->show[0] ? it->show : it->title);
        ui_set_text(rp_title, it->show[0] ? it->title : "");
        ui_set_text(lbl_artist, "");
        ui_set_text(lbl_title, "");
        ui_set_text(lbl_dls, "");
        return;
    }
    if (r->sid) {
        ui_set_text(lbl_station, r->label[0] ? r->label : "…");
        const char *pty = ui_pty_name(r->pty);
        if (ui_bt.speaker == BTCTL_SPK_ON)
            /* le son part vers l'enceinte : on le dit sous le nom de la station, à la place du
             * genre et du format */
            snprintf(buf, sizeof(buf), "%s  ·  %s  ·  " LV_SYMBOL_BLUETOOTH " %s", r->ensemble[0] ? r->ensemble : "—",
                     r->channel, ui_bt.speaker_name);
        else
            snprintf(buf, sizeof(buf), "%s  ·  %s%s%s%s%s", r->ensemble[0] ? r->ensemble : "—",
                     r->channel, pty[0] ? "  ·  " : "", pty,
                     r->format[0] ? "  ·  " : "", r->format);
        ui_set_text(lbl_sub, buf);
    } else {
        ui_set_text(lbl_station, stations_count() ? "Aucune station" : "Aucune station mémorisée");
        ui_set_text(lbl_sub, stations_count() ? "Choisissez une station ou une présélection"
                                              : "Lancez une recherche : Réglages " LV_SYMBOL_RIGHT " Stations");
    }

    if (r->state != RADIO_PLAYING) {
        ui_set_text(lbl_artist, r->sid || r->state == RADIO_ERROR ? ui_state_text(r->state) : "");
        ui_set_text_color(lbl_artist, r->state == RADIO_ERROR || r->state == RADIO_NO_SIGNAL
                                    ? UI_COL_RED : UI_COL_DIM);
        ui_set_text(lbl_title, "");
        ui_set_text(lbl_dls, "");
        return;
    }
    ui_set_text_color(lbl_artist, UI_COL_ACCENT);
    if (r->artist[0] || r->title[0]) {
        ui_set_text(lbl_artist, r->artist);
        ui_set_text(lbl_title, r->title);
        /* Le DLS ne fait souvent que répéter « artiste - titre » */
        bool same = strstr(r->dls, r->artist) && strstr(r->dls, r->title);
        ui_set_text(lbl_dls, same ? "" : r->dls);
    } else {
        /* Pas de DL Plus : le DLS prend la place principale */
        ui_set_text(lbl_artist, "");
        ui_set_text(lbl_title, "");
        ui_set_text(lbl_dls, r->dls);
    }
    lv_obj_set_y(lbl_dls, r->artist[0] || r->title[0] ? TOP_H + 176 : TOP_H + 100);
    ui_set_text_color(lbl_dls, r->artist[0] || r->title[0] ? UI_COL_DIM : UI_COL_TEXT);
}

static void time_text(char *buf, size_t n, uint32_t s)
{
    if (s >= 3600)
        snprintf(buf, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else
        snprintf(buf, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

/* Temps écoulé, curseur et durée de l'émission en replay */
static void refresh_rp_position(bool on)
{
    char buf[32];
    /* rien reçu encore : le curseur attend de savoir où il en est */
    bool ready = on && ui_rp.dur_s && (ui_rp.state != REPLAY_STARTING || ui_rp.pos_s);
    set_visible(rp_slider, ready);
    set_visible(rp_dur, ready);
    if (!on)
        return;
    ui_set_text_color(lbl_ts, UI_COL_ACCENT);
    if (!ready) {
        ui_set_text(lbl_ts, ui_rp.state == REPLAY_STARTING ? "Chargement…" : "");
        return;
    }
    if (rp_target < 0) {
        lv_slider_set_range(rp_slider, 0, (int32_t)ui_rp.dur_s);
        lv_slider_set_value(rp_slider, (int32_t)ui_rp.pos_s, LV_ANIM_OFF);
    }
    time_text(buf, sizeof buf, rp_target >= 0 ? (uint32_t)rp_target : ui_rp.pos_s);
    ui_set_text(lbl_ts, buf);
    time_text(buf, sizeof buf, ui_rp.dur_s);
    ui_set_text(rp_dur, buf);
}

/* Touche de pause : en pause, elle passe à l'ambre et son symbole clignote une fois par seconde */
static void show_pause(lv_obj_t *btn, bool paused)
{
    lv_obj_t *ico = lv_obj_get_child(btn, 0);
    bool amber = lv_obj_has_state(btn, LV_STATE_USER_1);
    if (paused != amber) {
        if (paused) {
            lv_obj_add_state(btn, LV_STATE_USER_1);
            lv_obj_set_style_bg_color(btn, UI_COL_ACCENT, 0);
            lv_obj_set_style_text_color(btn, UI_COL_ON_ACC, 0);
        } else {
            lv_obj_remove_state(btn, LV_STATE_USER_1);
            lv_obj_remove_local_style_prop(btn, LV_STYLE_BG_COLOR, 0);
            lv_obj_remove_local_style_prop(btn, LV_STYLE_TEXT_COLOR, 0);
        }
    }
    lv_opa_t opa = paused && lv_tick_get() % 1000 >= 500 ? LV_OPA_TRANSP : LV_OPA_COVER;
    if (lv_obj_get_style_opa(ico, 0) != opa)
        lv_obj_set_style_opa(ico, opa, 0);
}

static void set_enabled(lv_obj_t *o, bool on)
{
    if (on)
        lv_obj_remove_state(o, LV_STATE_DISABLED);
    else
        lv_obj_add_state(o, LV_STATE_DISABLED);
}

static void refresh_timeshift(void)
{
    const radio_status_t *r = &ui_rs;
    char buf[48];
    view_t v = view();
    bool web = v == VIEW_WEB;
    /* Une station s'entend, DAB+ ou en ligne : le différé se montre et se commande de la même façon.
     * Seule change la source des chiffres : le tampon de la radio, ou ce que le lecteur a gardé du flux. */
    bool tuned = web ? ui_rp.state == REPLAY_PLAYING || ui_rp.state == REPLAY_PAUSED
                     : v == VIEW_RADIO && r->state == RADIO_PLAYING;
    bool paused = v == VIEW_RADIO ? r->paused : (web || v == VIEW_REPLAY) && ui_rp.state == REPLAY_PAUSED;
    uint32_t delay = web ? ui_rp.delay_s : r->delay_s;
    uint32_t kept = web ? ui_rp.delay_s + ui_rp.back_s : r->buffer_s;   /* du plus ancien son gardé jusqu'au direct */
    bool late = tuned && (paused || delay);
    refresh_rp_position(v == VIEW_REPLAY);
    /* Au bout de la ligne, une seule touche : « DIRECT » quand on est en retard ; sinon « Replay »
     * (DAB+, si la station a un catalogue) ou « Favori » (radio en ligne) */
    set_visible(btn_live, late);
    /* « Replay » sans attendre que le DAB+ s'entende : il passe par le Wi-Fi (ui_replay_offered) */
    set_visible(btn_replay, v == VIEW_RADIO && !late && ui_replay_offered());
    set_visible(btn_web_fav, web && !late);
    if (web) {
        bool fav = webradio_fav_uid(ui_rp.web.url) != 0;
        if (fav != lv_obj_has_state(btn_web_fav, LV_STATE_CHECKED)) {
            if (fav)
                lv_obj_add_state(btn_web_fav, LV_STATE_CHECKED);
            else
                lv_obj_remove_state(btn_web_fav, LV_STATE_CHECKED);
        }
    }
    set_visible(bar_ts, late);
    /* Les trois touches valent pour le DAB+ et la radio en ligne ; le replay a les siennes, à la
     * place des stations */
    set_visible(btn_back, tuned);
    set_visible(btn_pause, tuned);
    set_visible(btn_fwd, tuned);
    lv_obj_set_y(lbl_ts, late ? TS_Y + 2 : TS_Y + 10);
    if (v == VIEW_REPLAY) {
        /* texte posé par refresh_rp_position */
    } else if (!tuned) {
        ui_set_text(lbl_ts, "");
    } else if (late) {
        snprintf(buf, sizeof(buf), "−%02u:%02u", (unsigned)(delay / 60), (unsigned)(delay % 60));
        ui_set_text(lbl_ts, buf);
        ui_set_text_color(lbl_ts, UI_COL_ACCENT);
        uint32_t span = kept ? kept : 1;
        lv_bar_set_range(bar_ts, 0, (int32_t)span);
        lv_bar_set_value(bar_ts, (int32_t)(span - (delay < span ? delay : span)), LV_ANIM_OFF);
    } else {
        ui_set_text(lbl_ts, "• EN DIRECT");
        ui_set_text_color(lbl_ts, UI_COL_GREEN);
    }
    set_enabled(btn_back, kept > delay + 1);                /* il reste de quoi reculer */
    set_enabled(btn_fwd, late);                             /* rien devant le direct */
    show_pause(btn_pause, tuned && paused);
    show_pause(btn_rp_pause, v == VIEW_REPLAY && paused);
    set_visible(pause_veil, paused);
}

/* Nom d'une station sur sa touche : deux lignes au plus. Les noms du DAB+ (16 caractères) y tiennent
 * toujours ; ceux des radios en ligne peuvent être bien plus longs, et sont alors coupés par « … ».
 * `out` reçoit le texte à afficher ; retourne la police qui convient. */
static const lv_font_t *preset_fit(const char *name, int32_t width, char *out, size_t size)
{
    const lv_font_t *font = preset_font(name, width);
    lv_point_t sz;
    snprintf(out, size, "%s", name);
    for (int pass = 0; pass < 2; pass++) {
        int32_t two = 2 * lv_font_get_line_height(font) - 2;    /* interligne de -2, comme le libellé */
        lv_text_get_size(&sz, out, font, 0, -2, width, LV_TEXT_FLAG_NONE);
        if (sz.y <= two)
            return font;
        if (font == &ui_font_20) {
            font = &ui_font_16;     /* d'abord plus petit */
            continue;
        }
        /* toujours trop long : on retire des caractères (entiers, en UTF-8) jusqu'à ce que « … » tienne */
        size_t n = strlen(name);
        if (n > size - 4)
            n = size - 4;
        while (n) {
            n--;
            while (n && ((unsigned char)name[n] & 0xC0) == 0x80)
                n--;
            size_t k = n;
            while (k && name[k - 1] == ' ')
                k--;
            snprintf(out, size, "%.*s…", (int)k, name);
            lv_text_get_size(&sz, out, font, 0, -2, width, LV_TEXT_FLAG_NONE);
            if (sz.y <= two)
                break;
        }
    }
    return font;
}

void scr_radio_refresh(void)
{
    char buf[48];
    struct tm t;
    ui_set_hidden(dot_maj, !(ui_gh.radio_new || ui_gh.module_new));
    clock_now(&t);
    if (clock_is_set()) {
        snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
        ui_set_text(lbl_clock, buf);
        snprintf(buf, sizeof(buf), "%s %d %s", ui_day_short[t.tm_wday], t.tm_mday, ui_month_short[t.tm_mon]);
        ui_set_text(lbl_date, buf);
    } else {
        ui_set_text(lbl_clock, "--:--");
        ui_set_text(lbl_date, "heure inconnue");
    }
    ui_next_alarm_text(buf, sizeof(buf), true);
    ui_set_text(lbl_alarm, buf);
    bool timer = ui_timer_widget_refresh(timer_w);
    if (timer != lv_obj_has_flag(lbl_date, LV_OBJ_FLAG_HIDDEN)) {
        if (timer) {
            lv_obj_add_flag(lbl_date, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(lbl_alarm, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(lbl_date, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(lbl_alarm, LV_OBJ_FLAG_HIDDEN);
        }
    }

    refresh_signal();
    refresh_bt();
    refresh_view();
    settings_t *s = settings_get();
    ui_volume_refresh();

    refresh_slide();
    refresh_programme();
    refresh_timeshift();

    /* Chaque touche : le nom de sa station, DAB+ ou en ligne ; encadrée si c'est elle qu'on écoute */
    bool web = web_view();
    int web_cur = web ? webradio_preset_find(ui_rp.web.url) : -1;
    for (int i = 0; i < UI_PRESETS; i++) {
        char name[WEBRADIO_NAME_MAX];
        app_preset_kind_t kind = app_preset_get(i, name, sizeof name);
        if (kind == APP_PRESET_EMPTY)
            snprintf(name, sizeof name, "—");
        if (strcmp(preset_shown[i], name) != 0) {
            char text[WEBRADIO_NAME_MAX + 4];
            snprintf(preset_shown[i], sizeof preset_shown[i], "%s", name);
            lv_obj_set_style_text_font(lbl_preset[i], preset_fit(name, (UI_W - 2 * UI_PAD - (UI_PRESETS - 1) * 8) / UI_PRESETS - 12,
                                                                 text, sizeof text), 0);
            lv_label_set_text(lbl_preset[i], text);
        }
        ui_set_text_color(lbl_preset[i], kind != APP_PRESET_EMPTY ? UI_COL_TEXT : UI_COL_FAINT);
        ui_set_hidden(ico_preset_web[i], kind != APP_PRESET_WEB);
        bool cur = kind == APP_PRESET_WEB ? web_cur == i : kind == APP_PRESET_DAB && !web && s->presets[i] == ui_rs.sid;
        ui_set_border_width(btn_preset[i], cur ? 2 : 0);
    }

    uint32_t left = app_timer_remaining_s();
    if (left)
        snprintf(buf, sizeof(buf), "%lu:%02lu", (unsigned long)(left / 60), (unsigned long)(left % 60));
    else
        snprintf(buf, sizeof(buf), "Minuteur");
    ui_set_text(lbl_timer, buf);
    ui_set_text_color(btn_timer, left ? UI_COL_ACCENT : UI_COL_TEXT);

    /* Effets : le nom de celui qui est en route, en ambre. Ils ne portent que sur la radio : pas
     * de fenêtre pendant l'écoute du téléphone ou d'un replay. Sans réception, elle reste accessible
     * s'il y a un effet à arrêter. */
    ui_fx_label(buf, sizeof(buf));
    bool fx_set = buf[0] != 0;
    ui_set_text(lbl_fx, fx_set ? buf : "Effets");
    ui_set_text_color(btn_fx, fx_set ? UI_COL_ACCENT : UI_COL_TEXT);
    set_enabled(btn_fx, view() == VIEW_RADIO && (fx_set || ui_rs.state == RADIO_PLAYING));
}
