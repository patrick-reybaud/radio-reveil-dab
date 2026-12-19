#include "majauto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "btctl.h"
#include "btlink.h"
#include "clock.h"
#include "fwupdate.h"
#include "log.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"
#include "task.h"

#define IDLE_CHECK_MS 60000u        /* veille sans un geste avant de chercher */
#define IDLE_INSTALL_MS 120000u     /* … et avant d'installer */
#define MARGIN_CHECK_S 900          /* réveil plus proche que cela : on n'entreprend rien */
#define MARGIN_INSTALL_S 1800
#define MARGIN_GOING_S 300          /* installation automatique déjà lancée : on l'abandonne */
#define RETRY_MS (2u * 3600 * 1000) /* recherche manquée : nouvel essai */
#define AUTO_TRIES 3                /* installations automatiques d'une même version, une par jour */

#define LINK_MS 40000u              /* le module s'allume, la liaison s'établit */
#define CHECK_MS 90000u
#define MODE_MS 120000u             /* redémarrage du module, Wi-Fi */
#define FILE_MS 360000u             /* un fichier */
#define TRIAL_MS 300000u            /* le module fait ses preuves */
#define NET_RETRIES 2               /* fichier coupé en route : on le redemande */
#define RESENDS 3                   /* liaison coupée un instant, ou module redémarré : de même */
#define OLD_BACK_MS 15000u          /* preuves : l'ancienne version encore là après ce temps est revenue */

typedef enum { S_IDLE, S_CHECK, S_MODE, S_MODULE, S_TRIAL, S_RADIO } step_t;

/* Noté par la tâche de liaison, lu par la boucle principale */
static struct {
    bool up;
    bool fresh;                      /* le module s'est présenté depuis que la liaison est là : `modem` est
                                      * bien sa version, et plus aucune présentation n'est attendue */
    bool bt_on;
    uint32_t hellos;                 /* démarrages du module vus depuis celui de la radio */
    char modem[MAJ_VERSION_MAX];
    /* réponse à la demande en cours */
    char radio[MAJ_VERSION_MAX], module[MAJ_VERSION_MAX], note[121];
    bool ok, done;
    char err[12];
    int8_t pct;
} in;

/* Boucle principale seulement */
static struct {
    step_t step;
    bool automatic;                  /* personne ne l'a demandé */
    bool sent;
    bool install_after;              /* installation demandée avant que la recherche soit faite */
    uint32_t since, hellos;
    int retries, resends;
    bool known;                      /* une recherche a abouti depuis le démarrage */
    char radio[MAJ_VERSION_MAX], module[MAJ_VERSION_MAX], note[121];
    int64_t checked_utc;
    int checked_yday;                /* jour réglé (recherche faite, ou rien à faire ce jour-là) */
    int tried_yday;                  /* jour de la dernière installation automatique */
    uint32_t retry_at;               /* 0 = rien à attendre */
    uint32_t news;                   /* résultats annoncés par fwupdate.c déjà vus */
    bool started;
    char error[96];
    char module_bad[MAJ_VERSION_MAX];    /* version que le module n'a pas pu garder */
    bool bt_cut;                     /* Bluetooth coupé le temps d'une recherche de soi-même */
    int retry_yday;
    bool install_error;              /* `error` vient d'une installation : il reste affiché jusqu'à la
                                      * suivante, ou jusqu'à la version d'après */
} st;

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

/* ---------------------------------------------------------------- tâche de liaison */

void majauto_link(bool up)
{
    LOCK();
    in.up = up;
    in.fresh = in.bt_on = false;
    UNLOCK();
}

static void copy_word(char *dst, size_t size, const char *src)
{
    size_t n = strcspn(src, " ");
    snprintf(dst, size, "%.*s", (int)(n < size ? n : 0), src);
}

void majauto_event(const char *m)
{
    if (!strncmp(m, "HELLO ", 6)) {          /* « HELLO bt_modem 0.8.0 cablage A » */
        const char *v = strchr(m + 6, ' ');
        LOCK();
        in.hellos++;
        in.fresh = true;
        copy_word(in.modem, sizeof in.modem, v ? v + 1 : "");
        UNLOCK();
        return;
    }
    if (!strncmp(m, "BT ON", 5) || !strcmp(m, "BT OFF")) {
        LOCK();
        in.bt_on = m[4] == 'N';
        UNLOCK();
        return;
    }
    if (strncmp(m, "MAJ ", 4))
        return;
    m += 4;
    LOCK();
    if (!strncmp(m, "R ", 2)) {
        copy_word(in.radio, sizeof in.radio, m + 2);
    } else if (!strncmp(m, "M ", 2)) {
        copy_word(in.module, sizeof in.module, m + 2);
    } else if (!strncmp(m, "N= ", 3)) {
        snprintf(in.note, sizeof in.note, "%s", m + 3);
    } else if (!strncmp(m, "N+ ", 3)) {
        size_t n = strlen(in.note);
        snprintf(in.note + n, sizeof in.note - n, "%s", m + 3);
    } else if (!strncmp(m, "P ", 2)) {
        in.pct = (int8_t)atoi(m + 2);
    } else if (!strcmp(m, "OK")) {
        in.ok = true;
    } else if (!strncmp(m, "DONE", 4)) {
        in.done = true;
    } else if (!strncmp(m, "ERR ", 4)) {
        copy_word(in.err, sizeof in.err, m + 4);
    }
    UNLOCK();
}

/* ---------------------------------------------------------------- outils */

static bool radio_newer(void)
{
    return st.known && maj_version_newer(st.radio, platform_version_number());
}

static bool module_newer(const char *modem)
{
    return st.known && maj_version_newer(st.module, modem);
}

/* Le module porte la version voulue, ou une plus récente parue depuis la recherche */
static bool module_there(const char *modem)
{
    return maj_version(modem) && !maj_version_newer(st.module, modem);
}

static bool modem_old(const char *v)
{
    return maj_version(v) && maj_version_newer(MAJAUTO_MODULE_MIN, v);
}

static const char *cause(const char *code)
{
    static const struct { const char *code, *text; } t[] = {
        {"NOWIFI", "aucun réseau Wi-Fi n'est réglé"},
        {"WIFI", "réseau Wi-Fi injoignable"},
        {"NET", "GitHub injoignable, ou connexion coupée"},
        {"NONE", "aucune version publiée"},
        {"FICHE", "fiche de la version illisible"},
        {"SIGN", "signature refusée, rien n'a été installé"},
        {"OLD", "cette version est déjà en place"},
        {"FILE", "fichier du module refusé"},
        {"BUSY", "le module est occupé"},
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(code, t[i].code))
            return t[i].text;
    return "le module a refusé la demande";
}

/* Le poste ne sert à rien en ce moment, et rien ne sonne avant `margin_s` */
static bool quiet(int margin_s)
{
    radio_status_t rs;
    btctl_status_t bt;
    if (app_mode() != APP_STANDBY || app_alarm_near(margin_s) || replay_active())
        return false;
    radio_get_status(&rs);
    btctl_get(&bt);
    return (rs.state == RADIO_OFF || rs.state == RADIO_ERROR) && !(bt.phone && bt.phone_playing);
}

static int today(void)
{
    struct tm l;
    clock_now(&l);
    return l.tm_yday;
}

/* Les deux versions publiées, en un nombre : reconnaît d'un jour à l'autre celles déjà essayées */
static uint16_t release_tag(void)
{
    uint32_t x = maj_version(st.radio) * 2654435761u ^ maj_version(st.module) * 2246822519u;
    uint16_t t = (uint16_t)(x ^ x >> 16);
    return t ? t : 1;
}

static bool may_auto_install(void)
{
    const settings_t *s = settings_get();
    return s->maj_auto && !(s->maj_tag == release_tag() && s->maj_tries >= AUTO_TRIES);
}

static void clear_reply(void)
{
    LOCK();
    in.radio[0] = in.module[0] = in.note[0] = in.err[0] = 0;
    in.ok = in.done = false;
    in.pct = -1;
    UNLOCK();
}

static void enter(step_t s)
{
    st.step = s;
    st.since = platform_uptime_ms();
    st.sent = false;
    clear_reply();
    LOCK();
    st.hellos = in.hellos;
    UNLOCK();
}

static void ask(const char *cmd)
{
    clear_reply();
    if (btlink_send(cmd)) {              /* file pleine : nouvel essai au passage suivant */
        st.sent = true;
        LOG("maj", "→ %s", cmd);
    }
}

/* Cette version ne sera plus installée d'office */
static void give_up_release(void)
{
    settings_t *s = settings_get();
    if (st.known)
        s->maj_tag = release_tag();
    s->maj_tries = AUTO_TRIES;
    settings_save();
}

/* `counts` : l'échec vient peut-être de la version, l'essai compte */
static void fail_as(const char *text, bool counts)
{
    settings_t *s = settings_get();
    bool check = st.step == S_CHECK;
    /* Ni le réseau coupé ni l'utilisateur qui reprend son poste ne disent rien de la version : l'essai
     * ne compte pas. Restent comptés ceux qui finissent par un redémarrage du poste. */
    if (!check && !counts && st.automatic && s->maj_tries && s->maj_tries < AUTO_TRIES) {
        s->maj_tries--;
        settings_save();
    }
    snprintf(st.error, sizeof st.error, "%s", text);
    LOG("maj", "%s : %s", check ? "recherche d'une nouvelle version" : "installation", text);
    if (check) {
        st.retry_at = (platform_uptime_ms() + RETRY_MS) | 1u;
        st.retry_yday = today();
    } else {
        fwupdate_mode(false);
    }
    st.install_error = !check;
    st.install_after = false;
    enter(S_IDLE);
}

static void fail(const char *text)
{
    fail_as(text, false);
}

/* Le module n'a pas gardé sa nouvelle version. La prochaine installation demandée passera outre, pour
 * que la radio reçoive au moins la sienne. */
static void fail_module(const char *text)
{
    snprintf(st.module_bad, sizeof st.module_bad, "%s", st.module);
    fail_as(text, true);
}

/* ---------------------------------------------------------------- étapes */

static void start_check(bool automatic)
{
    st.automatic = automatic;
    st.retry_at = 0;
    st.retries = 0;
    if (!automatic || !st.install_error)
        st.error[0] = 0;
    enter(S_CHECK);
}

static const char ALARM_NEAR[] = "un réveil ou le minuteur est trop proche, réessayez après";

static void start_install(bool automatic)
{
    settings_t *s = settings_get();
    if (!automatic && app_alarm_near(MARGIN_INSTALL_S)) {    /* le poste va redémarrer : pas si près */
        snprintf(st.error, sizeof st.error, "%s", ALARM_NEAR);
        st.install_error = true;
        st.install_after = false;
        return;
    }
    st.automatic = automatic;
    st.install_after = false;
    st.error[0] = 0;
    if (automatic) {
        /* compté avant de commencer : une version qui ferait redémarrer le poste compte aussi */
        st.tried_yday = today();
        if (s->maj_tag != release_tag()) {
            s->maj_tag = release_tag();
            s->maj_tries = 0;
        }
        s->maj_tries++;
        settings_save();
    }
    LOG("maj", "installation%s : radio %s, module %s", automatic ? " automatique" : "", st.radio, st.module);
    if (replay_active())
        replay_stop();                   /* le module va quitter le Bluetooth et le replay */
    fwupdate_mode(true);
    enter(S_MODE);
}

static void step_check(uint32_t waited)
{
    char modem[MAJ_VERSION_MAX], err[12];
    bool up, ok, bt_on;
    uint32_t hellos;
    LOCK();
    up = in.up && in.fresh;
    ok = in.ok;
    bt_on = in.bt_on;
    hellos = in.hellos;
    memcpy(modem, in.modem, sizeof modem);
    memcpy(err, in.err, sizeof err);
    UNLOCK();
    /* Le module vient d'être rallumé pour cela seulement : il ne doit ni appeler l'enceinte ni prendre le
     * téléphone. Le Bluetooth revient à son prochain démarrage, ou dès qu'on se sert du poste. */
    if (st.automatic && bt_on && btlink_send("BT OFF")) {
        st.bt_cut = true;
        LOCK();
        in.bt_on = false;
        UNLOCK();
    }
    if (!st.sent) {
        if (!up || !modem[0]) {
            if (waited > LINK_MS)
                fail("le module ne répond pas");
            return;
        }
        if (modem_old(modem)) {
            st.checked_yday = today();
            fail("module trop ancien, passez par la page web");
            return;
        }
        st.hellos = hellos;
        if (!st.retries)
            clear_reply();               /* renvoyée : la réponse à la première arrive peut-être déjà */
        st.sent = btlink_send("MAJ CHECK");
        return;
    }
    if (ok) {
        uint16_t before = release_tag();
        LOCK();
        memcpy(st.radio, in.radio, sizeof st.radio);
        memcpy(st.module, in.module, sizeof st.module);
        memcpy(st.note, in.note, sizeof st.note);
        UNLOCK();
        if (!maj_version(st.radio) || !maj_version(st.module)) {     /* une ligne s'est perdue */
            st.known = false;
            fail("réponse incomplète du module");
            return;
        }
        st.known = true;
        if (release_tag() != before)
            st.error[0] = 0;
        st.checked_utc = clock_is_set() ? clock_utc() : 0;
        st.checked_yday = today();
        LOG("maj", "versions publiées : radio %s, module %s%s", st.radio, st.module,
            radio_newer() || module_newer(modem) ? ", à installer" : ", déjà en place");
        bool go = st.install_after && (radio_newer() || module_newer(modem));
        enter(S_IDLE);
        if (go)
            start_install(false);
        return;
    }
    if (!strcmp(err, "BUSY")) {              /* il cherche déjà : demande renvoyée après une coupure */
        LOCK();
        in.err[0] = 0;
        UNLOCK();
    } else if (err[0]) {
        /* pas de réseau réglé : inutile de réessayer toutes les deux heures */
        if (!strcmp(err, "NOWIFI"))
            st.checked_yday = today();
        fail(cause(err));
    } else if (hellos != st.hellos && st.retries < RESENDS) {   /* liaison coupée, demande perdue ? */
        st.retries++;
        st.sent = false;
    } else if (waited > CHECK_MS) {
        fail("le module ne répond pas");
    }
}

/* Étape suivante une fois le mode lancé : le module, puis la radio, puis fini */
static void next_file(void)
{
    char modem[MAJ_VERSION_MAX];
    LOCK();
    memcpy(modem, in.modem, sizeof modem);
    UNLOCK();
    st.retries = st.resends = 0;
    bool skip = radio_newer() && !strcmp(st.module_bad, st.module);
    if (module_newer(modem) && !skip) {
        enter(S_MODULE);
    } else if (radio_newer() && !st.automatic && app_alarm_near(MARGIN_GOING_S)) {
        fail(ALARM_NEAR);
    } else if (radio_newer() && (!st.automatic || quiet(MARGIN_GOING_S))) {
        enter(S_RADIO);
    } else {
        LOG("maj", "installation terminée");
        fwupdate_mode(false);
        enter(S_IDLE);
    }
}

/* Fichier demandé, et le module s'est représenté : la liaison a été coupée un instant, ou il a
 * redémarré. On redemande ; s'il y travaille toujours, il répondra « BUSY » et l'on continue
 * d'attendre. */
static void resend(uint32_t hellos)
{
    if (st.resends++ >= RESENDS) {
        fail("la liaison avec le module est instable");
        return;
    }
    st.hellos = hellos;
    st.sent = false;
}

/* Réponse « MAJ ERR » : true si la demande est à refaire ou à laisser finir */
static bool tolerated(const char *err)
{
    if (!strcmp(err, "BUSY") && st.resends) {
        LOCK();
        in.err[0] = 0;
        UNLOCK();
        return true;
    }
    if ((!strcmp(err, "NET") || (!strcmp(err, "RADIO") && st.resends)) && st.retries < NET_RETRIES) {
        st.retries++;
        st.sent = false;
        return true;
    }
    return false;
}

static void step_install(uint32_t waited)
{
    fwupdate_info_t u;
    char modem[MAJ_VERSION_MAX], err[12], cmd[32];
    bool up, done;
    uint32_t hellos;
    fwupdate_get(&u);
    LOCK();
    up = in.up && in.fresh;
    done = in.done;
    hellos = in.hellos;
    memcpy(modem, in.modem, sizeof modem);
    memcpy(err, in.err, sizeof err);
    UNLOCK();

    /* Lancée d'elle-même, elle s'efface devant qui se sert du poste. Sauf pendant les preuves du
     * module : l'arrêter là jetterait sa nouvelle version ; elles ne gênent personne. */
    if (st.step != S_TRIAL && u.phase != FWUP_SAVING && u.phase != FWUP_INSTALLING) {
        if (st.automatic && !quiet(MARGIN_GOING_S)) {
            fail("remise à plus tard, le poste servait");
            return;
        }
        if (!st.automatic && app_alarm_near(MARGIN_GOING_S)) {    /* réglé, ou rappelé, depuis le départ */
            fail(ALARM_NEAR);
            return;
        }
    }
    if (u.phase == FWUP_OFF) {
        fail("le mode mise à jour s'est arrêté");
        return;
    }

    switch (st.step) {
    case S_MODE:
        if (u.phase == FWUP_READY && up && modem[0])
            next_file();
        else if (waited > MODE_MS)
            fail(u.no_wifi ? cause("NOWIFI") : u.wifi_failed ? cause("WIFI") : "le module ne répond pas");
        return;

    case S_MODULE:
        if (done) {
            enter(S_TRIAL);
            st.hellos = hellos;
            return;
        }
        if (!st.sent) {
            if (u.phase == FWUP_READY && up)
                ask("MAJ GET M");
        } else if (err[0]) {
            if (!tolerated(err))
                fail(cause(err));
            return;
        } else if (hellos != st.hellos) {
            if (up && module_there(modem))
                enter(S_TRIAL);          /* « MAJ DONE » s'est perdu, mais il a bien redémarré dessus */
            else
                resend(hellos);
            return;
        }
        break;

    case S_TRIAL:
        if (u.modem_new[0] && module_there(u.modem_new)) {
            next_file();
            return;
        }
        /* Les deux refus se lisent à la version du module : « refusé » seul se voit aussi un instant quand
         * la liaison saute, le temps que le module se redise à l'essai (fwupdate.c) */
        if (up && maj_version(modem) && !module_there(modem)) {
            if (u.modem_refused) {
                give_up_release();
                fail_module("le module n'a pas gardé sa nouvelle version");
                return;
            }
            if (hellos != st.hellos && waited > OLD_BACK_MS) {    /* revenu sans un mot : elle a planté */
                give_up_release();
                fail_module("la nouvelle version du module ne démarre pas");
                return;
            }
        }
        if (waited > TRIAL_MS)
            fail_module("le module n'a pas confirmé sa nouvelle version");
        return;

    case S_RADIO:
        if (u.phase == FWUP_SAVING || u.phase == FWUP_INSTALLING)
            return;                      /* tout est là : la carte va redémarrer */
        if (!st.sent) {
            if (u.phase == FWUP_READY && up) {
                snprintf(cmd, sizeof cmd, "MAJ GET R %s", platform_version_number());
                ask(cmd);
            }
        } else if (err[0]) {
            if (tolerated(err))
                return;
            if (!strcmp(err, "RADIO")) {
                char t[sizeof st.error];
                snprintf(t, sizeof t, "fichier de la radio refusé%s%s", u.error[0] ? " : " : "", u.error);
                fail(t);
            } else {
                fail(!strcmp(err, "FILE") ? "fichier de la radio introuvable" : cause(err));
            }
            return;
        } else if (hellos != st.hellos) {
            resend(hellos);
            return;
        }
        break;

    default:
        return;
    }
    if (waited > FILE_MS)
        fail("délai dépassé");
}

/* ---------------------------------------------------------------- boucle principale */

void majauto_tick(void)
{
    if (!st.started) {
        st.started = true;
        st.checked_yday = st.tried_yday = -1;
        in.pct = -1;
    }
    /* Au démarrage qui suit un retour en arrière : si c'est une installation automatique qui l'a
     * causé, cette version ne sera plus proposée d'office */
    fwupdate_info_t u;
    fwupdate_get(&u);
    if (u.news != st.news) {
        st.news = u.news;
        if (u.result == FWUP_REFUSED && settings_get()->maj_tries)
            give_up_release();
    }

    uint32_t waited = platform_uptime_ms() - st.since;
    if (st.step == S_CHECK) {
        step_check(waited);
        return;
    }
    if (st.step != S_IDLE) {
        step_install(waited);
        return;
    }

    /* Le module n'a pas redémarré depuis la recherche, et quelqu'un est là : son Bluetooth revient */
    if (st.bt_cut) {
        LOCK();
        bool gone = !in.up;
        UNLOCK();
        if (gone || ((app_mode() != APP_STANDBY || app_idle_ms() < 5000) && btlink_send("BT ON")))
            st.bt_cut = false;
    }

    /* De soi-même : le jour, en veille, et si personne n'a touché le poste depuis un moment */
    const settings_t *s = settings_get();
    if (s->maj_manual || !clock_is_set() || app_quiet_hours(clock_utc()) || u.phase != FWUP_OFF || fwupdate_busy())
        return;
    uint32_t idle = app_idle_ms();
    if (idle < IDLE_CHECK_MS)
        return;
    if (st.checked_yday != today()) {
        if (st.retry_yday != today())
            st.retry_at = 0;             /* un jour nouveau : on n'attend plus */
        if ((!st.retry_at || (int32_t)(platform_uptime_ms() - st.retry_at) >= 0) && quiet(MARGIN_CHECK_S))
            start_check(true);
        return;
    }
    char modem[MAJ_VERSION_MAX];
    LOCK();
    memcpy(modem, in.modem, sizeof modem);
    UNLOCK();
    if (idle >= IDLE_INSTALL_MS && (radio_newer() || module_newer(modem)) && st.tried_yday != today() &&
        may_auto_install() && quiet(MARGIN_INSTALL_S) && !app_quiet_hours(clock_utc() + MARGIN_INSTALL_S))
        start_install(true);
}

bool majauto_hold(void)
{
    return st.step != S_IDLE;
}

void majauto_check(void)
{
    if (st.step == S_IDLE)
        start_check(false);
}

void majauto_install(void)
{
    if (st.step != S_IDLE)
        return;
    char modem[MAJ_VERSION_MAX];
    LOCK();
    memcpy(modem, in.modem, sizeof modem);
    UNLOCK();
    if (radio_newer() || module_newer(modem))
        start_install(false);
    else {
        start_check(false);
        st.install_after = true;
    }
}

static bool can_cancel(const fwupdate_info_t *u)
{
    return st.step != S_IDLE && st.step != S_TRIAL && u->phase != FWUP_SAVING && u->phase != FWUP_INSTALLING;
}

void majauto_cancel(void)
{
    fwupdate_info_t u;
    fwupdate_get(&u);
    if (!can_cancel(&u))
        return;
    if (st.step != S_CHECK)
        fwupdate_mode(false);
    else if (st.automatic)
        st.retry_at = (platform_uptime_ms() + RETRY_MS) | 1u;
    LOG("maj", "abandon demandé");
    st.install_after = false;
    enter(S_IDLE);
}

void majauto_get(majauto_info_t *i)
{
    fwupdate_info_t u;
    memset(i, 0, sizeof *i);
    fwupdate_get(&u);
    LOCK();
    i->modem = in.up;
    memcpy(i->modem_version, in.modem, sizeof i->modem_version);
    int8_t pct = in.pct;
    UNLOCK();
    i->old_modem = modem_old(i->modem_version);
    i->phase = st.step == S_IDLE ? MAJAUTO_IDLE : st.step == S_CHECK ? MAJAUTO_CHECKING : MAJAUTO_INSTALLING;
    i->checked_utc = st.checked_utc;
    i->radio_new = radio_newer();
    i->module_new = module_newer(i->modem_version);
    memcpy(i->radio_version, st.radio, sizeof i->radio_version);
    memcpy(i->module_version, st.module, sizeof i->module_version);
    memcpy(i->note, st.note, sizeof i->note);
    memcpy(i->error, st.error, sizeof i->error);
    i->can_cancel = can_cancel(&u);
    i->percent = -1;
    switch (st.step) {
    case S_MODE: i->step = "Le module redémarre et rejoint le Wi-Fi…"; break;
    case S_MODULE:
        i->step = "Module : téléchargement";
        i->percent = pct;
        break;
    case S_TRIAL: i->step = "Module : il redémarre et fait ses preuves…"; break;
    case S_RADIO:
        i->step = u.phase == FWUP_SAVING ? "Radio : vérification…"
                  : u.phase == FWUP_INSTALLING && app_restart_unwelcome() ? "Radio : prête, elle attend la fin du réveil…"
                  : u.phase == FWUP_INSTALLING ? "Radio : installation, l'écran va s'éteindre…"
                  : u.phase == FWUP_RECEIVING ? "Radio : téléchargement" : "Radio : préparation…";
        i->percent = u.phase == FWUP_RECEIVING ? (int8_t)u.percent : -1;
        break;
    default: i->step = ""; break;
    }
}
