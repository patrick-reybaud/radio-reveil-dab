/* Déclarer un bug : bouton de Réglages › Infos.
 *
 * D'abord un QR code : il ouvre sur le téléphone la page du poste, où un bouton copie le journal (page.html,
 * section Bugs). Rien à régler d'avance, et rien n'est public.
 *
 * De là, l'envoi d'un ticket sur GitHub, pour qui a donné un jeton au module : on saisit un titre au
 * clavier ; le module en fait un ticket avec le journal du poste (bt/bugctl.h). Une seconde fenêtre suit
 * l'envoi et dit ce qu'il en est advenu ; fermée avant la fin, une notification le dit à sa place. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "bugctl.h"
#include "ui_priv.h"

static lv_obj_t *page;          /* fenêtre du QR code, NULL si fermée */
static ui_visit_t visit;
static lv_obj_t *win;           /* fenêtre de suivi d'un ticket, NULL si fermée */
static lv_obj_t *lbl_title, *lbl_state, *lbl_sub, *bar, *btn_retry;
static bugctl_status_t st;
static uint32_t shown_seq;
static bool follow;             /* une déclaration lancée d'ici n'a pas encore dit son issue */
/* Titre d'une déclaration qui n'a pas abouti : le clavier le repropose */
static char draft[BUGCTL_TITLE_MAX + 1];

static bool working(void)
{
    return st.phase == BUGCTL_SENDING || st.phase == BUGCTL_WORKING;
}

bool ui_bug_busy(void)
{
    return win && working();
}

/* « Ticket n° 12 créé » ; sans numéro si GitHub ne l'a pas rendu */
static void done_text(char *buf, size_t n)
{
    if (st.number)
        snprintf(buf, n, "Ticket n° %lu créé", (unsigned long)st.number);
    else
        snprintf(buf, n, "Ticket créé");
}

static void refresh(void)
{
    char buf[200];
    shown_seq = st.seq;
    snprintf(buf, sizeof buf, "« %s »", st.title);
    ui_set_text(lbl_title, buf);
    lv_color_t state_col = UI_COL_TEXT, sub_col = UI_COL_DIM;
    switch (st.phase) {
    case BUGCTL_DONE:
        done_text(buf, sizeof buf);
        ui_set_text(lbl_state, buf);
        ui_set_text(lbl_sub, "Le journal du poste y est joint. GitHub vous prévient par courriel.");
        state_col = UI_COL_GREEN;
        break;
    case BUGCTL_FAILED:
        ui_set_text(lbl_state, "Le ticket n'est pas parti");
        ui_set_text(lbl_sub, st.error);
        sub_col = UI_COL_RED;
        break;
    default:
        ui_set_text(lbl_state, "Déclaration en cours…");
        ui_set_text(lbl_sub, st.step ? st.step : "");
        break;
    }
    ui_set_text_color(lbl_state, state_col);
    ui_set_text_color(lbl_sub, sub_col);
    if (working())
        lv_bar_set_value(bar, st.percent, LV_ANIM_OFF);
    ui_set_hidden(bar, !working());
    ui_set_hidden(btn_retry, st.phase != BUGCTL_FAILED);
}

static void closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != win)
        return;
    win = NULL;
    /* Issue lue : la prochaine fois, on saisit un nouveau titre. Après un échec, celui-ci est gardé
     * pour le clavier. Fermée par le poste (réveil, délai), la fenêtre se rouvrira sur son issue. */
    if (!ui_modal_closed_by_user() || working())
        return;
    snprintf(draft, sizeof draft, "%s", st.phase == BUGCTL_FAILED ? st.title : "");
    follow = false;
    bugctl_clear();
}

static void retry_cb(lv_event_t *e)
{
    (void)e;
    bugctl_report(st.title);
    follow = true;
    bugctl_get(&st);
    refresh();
}

static void window_open(void)
{
    win = ui_modal_open("Déclarer un bug");
    lv_obj_add_event_cb(win, closed_cb, LV_EVENT_DELETE, NULL);

    lbl_title = ui_label(win, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_title, 0, 0);
    lv_obj_set_width(lbl_title, UI_CONTENT_W);
    lv_label_set_long_mode(lbl_title, LV_LABEL_LONG_DOT);
    lbl_state = ui_label(win, "", &ui_font_28, UI_COL_TEXT);
    lv_obj_set_pos(lbl_state, 0, 40);
    lbl_sub = ui_label(win, "", &ui_font_20, UI_COL_DIM);
    lv_obj_set_pos(lbl_sub, 0, 86);
    lv_obj_set_size(lbl_sub, UI_CONTENT_W, 4 * lv_font_get_line_height(&ui_font_20) + 6);
    lv_label_set_long_mode(lbl_sub, LV_LABEL_LONG_WRAP);
    bar = lv_bar_create(win);
    lv_obj_set_size(bar, UI_CONTENT_W, 12);
    lv_obj_set_pos(bar, 0, 130);
    lv_obj_set_style_bg_color(bar, UI_COL_LINE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, UI_COL_ACCENT, LV_PART_INDICATOR);
    btn_retry = ui_btn(win, LV_SYMBOL_REFRESH "  Réessayer", &ui_font_20, retry_cb, NULL);
    lv_obj_set_size(btn_retry, 320, 60);
    lv_obj_set_pos(btn_retry, 0, 214);

    lv_obj_t *l = ui_label(win, "Le ticket est public, comme le dépôt GitHub du poste. Il porte l'état et le journal du "
                                "poste, où les adresses MAC, les noms de réseaux et d'appareils sont masqués. Ni mot de "
                                "passe ni clé n'y figurent.",
                           &ui_font_16, UI_COL_FAINT);
    lv_obj_set_width(l, UI_CONTENT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    bugctl_get(&st);
    refresh();
}

static void title_cb(const char *text, void *user)
{
    (void)user;
    if (!text)
        return;                 /* clavier fermé par sa croix : rien n'est déclaré */
    /* rien que des espaces, ou presque : ce n'est pas un titre */
    size_t letters = 0;
    for (const char *p = text; *p; p++)
        letters += *p != ' ';
    if (letters < BUGCTL_TITLE_MIN) {
        ui_toast("Il faut un titre pour déclarer un bug");
        return;
    }
    draft[0] = 0;
    bugctl_report(text);
    follow = true;
    window_open();
}

/* ---------------------------------------------------------------- QR code vers la page du poste */

static void page_closed_cb(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == page)
        page = NULL;
}

/* Ticket sur GitHub : le clavier du titre */
static void ticket_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_gh.modem) {
        ui_toast("Module sans fil non relié");
        return;
    }
    if (maj_version_newer(BUGCTL_MODULE_MIN, ui_gh.modem_version)) {
        ui_toast("Il faut le module " BUGCTL_MODULE_MIN " : Mises à jour");
        return;
    }
    ui_kbd_open(&(ui_kbd_cfg_t){.title = "Ticket GitHub", .initial = draft, .upper = !draft[0],
                                .min_len = BUGCTL_TITLE_MIN, .max_len = BUGCTL_TITLE_MAX,
                                .hint = "Le titre du bug, en quelques mots. Le journal du poste est joint au ticket."},
                title_cb, NULL);
}

static void page_open(void)
{
    page = ui_modal_open("Déclarer un bug");
    lv_obj_add_event_cb(page, page_closed_cb, LV_EVENT_DELETE, NULL);
    ui_visit_create(&visit, page, "bugs", "3.  Touchez « Copier le journal », puis collez-le dans votre message.",
                    NULL);

    lv_obj_t *b = ui_btn(page, "Envoyer un ticket GitHub", &ui_font_20, ticket_cb, NULL);
    lv_obj_set_size(b, 300, 52);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *l = ui_label(page, "Autre voie, avec un jeton donné une fois dans la page. Le ticket est public.",
                           &ui_font_16, UI_COL_DIM);
    lv_obj_set_width(l, UI_CONTENT_W - 300 - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_BOTTOM_RIGHT, 0, -6);
    ui_visit_refresh(&visit);
}

void ui_bug_start(void)
{
    bugctl_get(&st);
    /* Un ticket en cours d'envoi, ou dont l'issue n'a pas été lue : on le montre */
    if (st.phase != BUGCTL_IDLE)
        window_open();
    else
        page_open();
}

void ui_bug_tick(void)
{
    bugctl_get(&st);
    if (page)
        ui_visit_refresh(&visit);
    if (win) {
        if (st.seq != shown_seq)
            refresh();
        return;
    }
    /* Fenêtre fermée avant la fin : l'issue est dite par une notification, radio allumée. Un échec
     * reste à lire : le bouton des Infos rouvre la fenêtre, avec sa cause. */
    if (!follow || working() || st.phase == BUGCTL_IDLE || app_mode() != APP_RADIO)
        return;
    follow = false;
    if (st.phase == BUGCTL_DONE) {
        char buf[48];
        done_text(buf, sizeof buf);
        ui_toast(buf);
        bugctl_clear();
    } else {
        ui_toast("Bug non déclaré : Réglages, Infos");
    }
}
