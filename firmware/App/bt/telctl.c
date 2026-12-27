#include "telctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "btctl.h"
#include "btlink.h"
#include "log.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"
#include "stations.h"
#include "task.h"

#define WATCH_MS 5000u          /* la radio dit ses changements tant que la page a redemandé l'état depuis moins que cela */
#define HOLD_MS 20000u          /* et garde le module allumé en veille : plus long, des messages peuvent se perdre */
#define TEXT_PART 41            /* octets de texte par message : « TEL T » et l'espace en prennent six sur 47 */
#define LIST_PER_POLL 4         /* messages de la liste par tour : la file de la liaison n'est pas à elle seule */
#define ORDERS 8
#define VOL_STEP 2              /* un cran des boutons − et + de la page */

/* Ordres reçus par la tâche de liaison, pris par celle de l'interface : sous section critique */
#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

typedef enum { O_ON, O_OFF, O_VOL, O_VOL_STEP, O_PRESET, O_STEP, O_SID, O_STOP, O_SNOOZE } order_kind_t;
typedef struct {
    uint8_t kind;
    int32_t arg;
} order_t;

static struct {
    order_t q[ORDERS];
    uint8_t n;
    bool watching;              /* la page regarde : `watch_ms` est frais */
    uint32_t watch_ms;
    bool force;                 /* « TEL ? » : tout redire */
    bool list;                  /* « TEL LIST » : la liste est demandée */
    bool bad;                   /* un ordre illisible : à dire */
    bool held;                  /* la page est ouverte : `hold_ms` est frais */
    uint32_t hold_ms;
} in;

/* Copies de travail de la tâche de l'interface, remplies avant d'être lues : sur la carte, en SDRAM
 * (CMakeLists.txt), la mémoire interne est comptée */
#ifdef TELCTL_SDRAM
#define TEL_BIG __attribute__((section(".sdram")))
#else
#define TEL_BIG
#endif
static radio_status_t w_rs TEL_BIG;
static replay_status_t w_rp TEL_BIG;
static btctl_status_t w_bt TEL_BIG;
static char w_name[64] TEL_BIG, w_text[200] TEL_BIG, w_label[64] TEL_BIG;

/* Ce qui a été dit au module, et où en est l'envoi de la liste (tâche de l'interface seulement) */
static char said_e[48], said_n[48], said_t[48], said_u[48];
static int list_at = -1;        /* -1 : pas d'envoi en cours ; 0 à 7 : présélections ; 8 + i : station i ; puis la fin */

/* Coupe un texte à `max` octets sans couper un caractère, et y remplace ce qui n'est pas imprimable */
static size_t cut(char *dst, const char *src, size_t max)
{
    size_t n = strlen(src);
    if (n > max) {
        n = max;
        while (n && ((unsigned char)src[n] & 0xC0) == 0x80)
            n--;
    }
    for (size_t i = 0; i < n; i++)
        dst[i] = (unsigned char)src[i] < 0x20 ? ' ' : src[i];
    while (n && dst[n - 1] == ' ')
        n--;
    dst[n] = 0;
    return n;
}

static bool push(uint8_t kind, int32_t arg)
{
    bool ok;
    LOCK();
    ok = in.n < ORDERS;
    if (ok)
        in.q[in.n++] = (order_t){kind, arg};
    UNLOCK();
    return ok;
}

/* Un nombre et rien d'autre ; false si ce n'en est pas un */
static bool number(const char *s, int base, long *v)
{
    char *end;
    if (!*s || *s == ' ' || *s == '+' || *s == '-')
        return false;
    *v = strtol(s, &end, base);
    return !*end;
}

bool telctl_event(const char *m)
{
    if (strncmp(m, "TEL", 3) || (m[3] && m[3] != ' '))
        return false;
    const char *a = m[3] ? m + 4 : "";
    long v;
    bool ok = true;
    LOCK();
    in.held = true;             /* quel que soit le message : une page est ouverte */
    in.hold_ms = platform_millis();
    UNLOCK();
    if (!strcmp(a, "?") || !strcmp(a, "W")) {
        LOCK();
        in.watching = true;
        in.watch_ms = platform_millis();
        if (a[0] == '?')
            in.force = true;
        UNLOCK();
    } else if (!strcmp(a, "ON")) {
        ok = push(O_ON, 0);
    } else if (!strcmp(a, "OFF")) {
        ok = push(O_OFF, 0);
    } else if (!strcmp(a, "STOP")) {
        ok = push(O_STOP, 0);
    } else if (!strcmp(a, "SNOOZE")) {
        ok = push(O_SNOOZE, 0);
    } else if (!strcmp(a, "VOL+")) {
        ok = push(O_VOL_STEP, VOL_STEP);
    } else if (!strcmp(a, "VOL-")) {
        ok = push(O_VOL_STEP, -VOL_STEP);
    } else if (!strncmp(a, "VOL ", 4)) {
        ok = number(a + 4, 10, &v) && v >= 0 && v <= 100 && push(O_VOL, v);
    } else if (!strncmp(a, "P ", 2)) {
        ok = number(a + 2, 10, &v) && v >= 1 && v <= PRESETS_MAX && push(O_PRESET, v - 1);
    } else if (!strcmp(a, "NEXT")) {
        ok = push(O_STEP, 1);
    } else if (!strcmp(a, "PREV")) {
        ok = push(O_STEP, -1);
    } else if (!strncmp(a, "SID ", 4)) {
        ok = number(a + 4, 16, &v) && v > 0 && v <= 0xFFFF && push(O_SID, v);
    } else if (!strcmp(a, "LIST")) {
        LOCK();
        in.list = true;
        UNLOCK();
    } else {
        ok = false;
    }
    if (!ok) {
        LOCK();
        in.bad = true;
        UNLOCK();
    }
    return true;
}

void telctl_link(bool up)
{
    (void)up;
    LOCK();
    /* Les ordres d'avant la coupure ne valent plus, et le module redemandera l'état. La page, elle, est
     * peut-être toujours ouverte : le module reste gardé le temps qu'elle se manifeste à nouveau. */
    in.n = 0;
    in.watching = in.force = in.list = in.bad = false;
    UNLOCK();
}

bool telctl_hold(void)
{
    return in.held;
}

/* Station DAB+ suivante ou précédente de la liste (triée par nom), à partir de celle en cours */
static void step(int dir)
{
    int n = stations_count();
    if (n <= 0)
        return;
    radio_get_status(&w_rs);
    uint16_t sid = w_rs.sid ? w_rs.sid : settings_get()->last_sid;
    int at = -1;
    for (int i = 0; i < n; i++) {
        const station_t *st = stations_get(i);
        if (st && st->sid == sid)
            at = i;
    }
    at = at < 0 ? (dir > 0 ? 0 : n - 1) : (at + dir + n) % n;
    const station_t *to = stations_get(at);     /* (la liste a pu changer depuis qu'on l'a comptée) */
    if (to)
        app_play_station(to->sid);
}

static void run(const order_t *o)
{
    app_user_activity();        /* un ordre de la page vaut un geste : l'écran se rallume, rien ne s'installe par-dessus */
    /* Un réveil sonne : l'écran n'offre alors que l'arrêt et le rappel ; la page de même. Le volume de
     * l'écoute ne s'entendrait pas (le réveil a le sien), et resterait changé pour la suite. */
    if (app_mode() == APP_RINGING && o->kind != O_STOP && o->kind != O_SNOOZE)
        return;
    switch (o->kind) {
    case O_ON:
        if (app_mode() == APP_STANDBY)
            app_radio_on();
        break;
    case O_OFF:
        if (app_mode() == APP_RADIO)
            app_standby();
        break;
    case O_VOL:
        app_set_volume((uint8_t)o->arg);
        break;
    case O_VOL_STEP:
        app_volume_step((int)o->arg);
        break;
    case O_PRESET:
        app_play_preset((int)o->arg);
        break;
    case O_STEP:
        step((int)o->arg);
        break;
    case O_SID:
        if (stations_find((uint16_t)o->arg))
            app_play_station((uint16_t)o->arg);
        break;
    case O_STOP:
        if (app_mode() == APP_RINGING)
            app_alarm_stop();
        else if (app_timer_ringing())
            app_timer_dismiss();
        break;
    case O_SNOOZE:
        if (app_mode() == APP_RINGING)
            app_snooze();
        break;
    default:
        break;
    }
    if (o->kind == O_VOL || o->kind == O_VOL_STEP)
        return;                 /* un curseur que l'on tire en envoie plusieurs par seconde : pas au journal */
    LOG("tel", "ordre de la page : %s %ld",
        o->kind == O_ON ? "marche" : o->kind == O_OFF ? "veille" : o->kind == O_VOL ? "volume" : o->kind == O_PRESET ? "présélection"
        : o->kind == O_STEP ? "station voisine" : o->kind == O_STOP ? "arrêt de la sonnerie" : o->kind == O_SNOOZE ? "rappel" : "station",
        (long)(o->kind == O_PRESET ? o->arg + 1 : o->arg));
}

/* Envoie `msg` s'il diffère de ce qui a été dit (ou si tout est à redire) ; false : la file est pleine */
static bool say(char *said, const char *msg, bool force)
{
    if (!force && !strcmp(said, msg))
        return true;
    if (!btlink_send(msg))
        return false;
    snprintf(said, 48, "%s", msg);
    return true;
}

/* Signature des présélections et de la liste des stations : par elle le module sait que sa copie ne vaut
 * plus, sans que la liste soit renvoyée pour rien. Jamais 0. */
static uint16_t list_sig(void)
{
    char *label = w_label;
    uint32_t h = 2166136261u;
    int n = stations_count();
    for (int i = 0; i < PRESETS_MAX; i++) {
        h = (h ^ (uint8_t)app_preset_get(i, label, sizeof w_label)) * 16777619u;
        for (const char *p = label; *p; p++)
            h = (h ^ (uint8_t)*p) * 16777619u;
        h *= 16777619u;
    }
    for (int i = 0; i < n; i++) {
        const station_t *st = stations_get(i);
        if (!st)
            break;
        h = (h ^ (st->sid & 0xFF)) * 16777619u;
        h = (h ^ (st->sid >> 8)) * 16777619u;
        for (const char *p = st->label; *p; p++)
            h = (h ^ (uint8_t)*p) * 16777619u;
        h *= 16777619u;
    }
    uint16_t s = (uint16_t)(h ^ (h >> 16));
    return s ? s : 1;
}

/* L'état, tel que l'écran le montre : ce qui s'écoute et son texte */
static bool tell_state(bool force)
{
    radio_status_t *const rsp = &w_rs;
    replay_status_t *const rpp = &w_rp;
    btctl_status_t *const btp = &w_bt;
    char *const name = w_name, *const text = w_text;
    char part[TEXT_PART + 1], msg[48];
    const settings_t *s = settings_get();
    app_mode_t mode = app_mode();
    char source = '-';
    uint16_t sid = 0;
    name[0] = text[0] = 0;
    btctl_get(btp);
    replay_get(rpp);
    radio_get_status(rsp);
    if (btp->phone_playing) {    /* le téléphone joue aussi poste en veille : le poste ne s'endort pas pendant ce temps */
        source = 'T';
        snprintf(name, sizeof w_name, "%s", btp->phone_name[0] ? btp->phone_name : "Téléphone");
        snprintf(text, sizeof w_text, "%s%s%s", btp->title, btp->title[0] && btp->artist[0] ? " · " : "", btp->artist);
    } else if (mode != APP_STANDBY && rpp->state != REPLAY_OFF) {
        source = rpp->live ? 'W' : 'R';
        snprintf(name, sizeof w_name, "%s",
                 rpp->live ? (rpp->web.name[0] ? rpp->web.name : rpp->item.show) : (rpp->station[0] ? rpp->station : rpp->item.show));
        snprintf(text, sizeof w_text, "%s", rpp->live ? rpp->now : rpp->item.title);
    } else if (mode != APP_STANDBY && rsp->sid) {
        source = 'D';
        sid = rsp->sid;
        snprintf(name, sizeof w_name, "%s", rsp->label);
        if (rsp->title[0])
            snprintf(text, sizeof w_text, "%s%s%s", rsp->title, rsp->artist[0] ? " · " : "", rsp->artist);
        else
            snprintf(text, sizeof w_text, "%s", rsp->dls);
    }
    /* la signature : refaite quand tout est redit (toutes les dix secondes, page ouverte), ou après une recherche */
    static uint16_t sig;
    static int sig_n = -1;
    if (force || !sig || stations_count() != sig_n) {
        sig = list_sig();
        sig_n = stations_count();
    }
    snprintf(msg, sizeof msg, "TEL E %d %u %u %c %X %d %X",
             mode == APP_RINGING ? 2 : app_timer_ringing() ? 3 : mode == APP_STANDBY ? 0 : 1, s->volume, s->volume_max, source, sid,
             stations_count(), sig);
    if (!say(said_e, msg, force))
        return false;
    cut(part, name, TEXT_PART);
    snprintf(msg, sizeof msg, "TEL N %s", part);
    if (!say(said_n, msg, force))
        return false;
    /* Le texte en deux messages au plus, coupé entre deux mots quand il y en a : le module recolle les
     * deux moitiés par un espace. La suite est dite même vide : il garde les deux moitiés à part, sans
     * cela il garderait la suite d'un texte d'avant. */
    size_t len = strlen(text), n = len;
    if (len > TEXT_PART) {
        n = TEXT_PART;
        while (n && ((unsigned char)text[n] & 0xC0) == 0x80)
            n--;
        size_t sp = n;
        while (sp && text[sp] != ' ')
            sp--;
        if (sp)
            n = sp;             /* un mot trop long pour un message est coupé tel quel */
    }
    memcpy(msg, text, n);
    msg[n] = 0;
    cut(part, msg, TEXT_PART);
    snprintf(msg, sizeof msg, "TEL T %s", part);
    if (!say(said_t, msg, force))
        return false;
    const char *rest = text + n;
    while (*rest == ' ')
        rest++;
    cut(part, rest, TEXT_PART);
    snprintf(msg, sizeof msg, "TEL U %s", part);
    return say(said_u, msg, force);
}

/* Un élément de la liste demandée : présélections, puis stations, puis la fin. false : file pleine. */
static bool tell_list_item(void)
{
    char *label = w_label, part[36], msg[48];
    int n = stations_count(), i = list_at - PRESETS_MAX;
    const station_t *st = i >= 0 && i < n ? stations_get(i) : NULL;
    /* la fin : après la dernière station, ou plus tôt si la liste a changé pendant l'envoi (le module, à
     * qui il en manque alors, la redemande) */
    bool end = i >= 0 && !st;
    if (i < 0) {
        app_preset_kind_t k = app_preset_get(list_at, label, sizeof w_label);
        cut(part, label, 34);
        snprintf(msg, sizeof msg, "TEL K %d %c %s", list_at + 1, k == APP_PRESET_DAB ? 'D' : k == APP_PRESET_WEB ? 'W' : '-', part);
    } else if (st) {
        cut(part, st->label, 30);
        snprintf(msg, sizeof msg, "TEL S %d %X %s", i, st->sid, part);
    } else {
        snprintf(msg, sizeof msg, "TEL L %d", n);
    }
    if (!btlink_send(msg))
        return false;
    list_at = end ? -1 : list_at + 1;
    return true;
}

void telctl_poll(void)
{
    order_t q[ORDERS];
    uint8_t n;
    bool force, list, bad, watching;
    LOCK();
    n = in.n;
    memcpy(q, in.q, sizeof q);
    in.n = 0;
    force = in.force;
    list = in.list;
    bad = in.bad;
    in.list = false;
    /* l'échéance n'est comparée à l'heure que tant qu'elle est fraîche (voir btlink.c, phone_hot) */
    if (in.watching && platform_millis() - in.watch_ms >= WATCH_MS)
        in.watching = false;
    if (in.held && platform_millis() - in.hold_ms >= HOLD_MS)
        in.held = false;
    watching = in.watching;
    UNLOCK();
    for (uint8_t i = 0; i < n; i++)
        run(&q[i]);
    if (bad && btlink_send("TEL ERR ARG")) {
        LOCK();
        in.bad = false;
        UNLOCK();
    }
    if (list)
        list_at = 0;            /* redemandée en cours d'envoi : elle repart du début */
    /* L'état : tout redire après « TEL ? », sinon ce qui a changé, tant que la page regarde. Un ordre
     * exécuté change l'état : la page le voit au tour suivant. */
    if ((force || watching) && tell_state(force) && force) {
        LOCK();
        in.force = false;
        UNLOCK();
    }
    for (int i = 0; i < LIST_PER_POLL && list_at >= 0; i++)
        if (!tell_list_item())
            break;
}
