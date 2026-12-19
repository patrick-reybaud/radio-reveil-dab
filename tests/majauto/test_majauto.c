/* Mise à jour par GitHub, vue de la radio : le vrai majauto.c face à un faux module, un faux GitHub et
 * un faux fwupdate.c, seconde par seconde, sur plusieurs jours.
 *
 * Le faux module a les défauts qu'on peut craindre du vrai : Wi-Fi absent, GitHub muet, fichier coupé
 * en route, liaison qui saute, version neuve qui ne démarre pas, messages perdus. Dans tous les cas la
 * radio doit finir au repos, module rendu au Bluetooth, et n'avoir rien entrepris pendant qu'on se
 * servait d'elle.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "btctl.h"
#include "btlink_proto.h"
#include "clock.h"
#include "fwupdate.h"
#include "majauto.h"
#include "platform.h"
#include "radio.h"
#include "replay.h"
#include "settings.h"

int verbose;
static int fails, checks;
static const char *scene = "";
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC (%s) ligne %d : %s\n", scene, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------------- le poste */

static uint32_t now_ms;                  /* tick de la carte : figé pendant le mode Stop */
static uint32_t slept_ms;                /* temps passé en Stop */
static int64_t utc;                      /* heure locale = UTC dans cet essai */
static uint32_t touched_ms;
static app_mode_t mode;
static int64_t alarm_utc;
static bool clock_ok, replay_on, phone;
static uint32_t timer_s;
static settings_t set;
static char radio_version[12];
static int radio_reboots, saves;

uint32_t platform_millis(void) { return now_ms; }
uint32_t platform_uptime_ms(void) { return now_ms + slept_ms; }
/* Comme sur la carte : platform_version() porte aussi la date, platform_version_number() non */
const char *platform_version(void) { static char v[40]; snprintf(v, sizeof v, "%s (Dec 19 2026)", radio_version); return v; }
const char *platform_version_number(void) { return radio_version; }
app_mode_t app_mode(void) { return mode; }
static int64_t snooze_utc;
bool app_alarm_near(int margin_s)
{
    return mode == APP_RINGING || timer_s || (alarm_utc && alarm_utc - utc < margin_s) || (snooze_utc && snooze_utc - utc < margin_s);
}
bool app_restart_unwelcome(void) { return app_alarm_near(120) || snooze_utc; }
uint32_t app_idle_ms(void) { return platform_uptime_ms() - touched_ms; }
bool clock_is_set(void) { return clock_ok; }
int64_t clock_utc(void) { return utc; }
void clock_now(struct tm *t) { time_t x = (time_t)utc; gmtime_r(&x, t); }
static bool no_night;                    /* heures de nuit égales dans les réglages : pas de nuit */
bool app_quiet_hours(int64_t t) { int h = (int)(t / 3600 % 24); return no_night ? h < 9 || h >= 20 : h >= 22 || h < 7; }
bool replay_active(void) { return replay_on; }
void replay_stop(void) { replay_on = false; }
void radio_get_status(radio_status_t *r) { memset(r, 0, sizeof *r); r->state = mode == APP_STANDBY ? RADIO_OFF : RADIO_PLAYING; }
void btctl_get(btctl_status_t *b) { memset(b, 0, sizeof *b); b->phone = b->phone_playing = phone; }
settings_t *settings_get(void) { return &set; }
void settings_save(void) { saves++; }

/* ---------------------------------------------------------------- le module et GitHub */

static struct {
    char version[12], pub_module[12], pub_radio[12];
    bool asleep;                         /* tenu en reset par la veille */
    bool up;
    uint32_t boot_left, job_left;        /* secondes */
    uint32_t hello_left;                 /* le module répond à HELLO un peu après le retour de la liaison */
    uint32_t trial_word_left;            /* puis se redit à l'essai, encore un peu après */
    bool update_mode;                    /* tourne sans Bluetooth */
    char trial_from[12];                 /* version d'avant, à l'essai */
    uint32_t trial_left;
    enum { J_NONE, J_CHECK, J_MODULE, J_RADIO } job;
    /* pannes */
    const char *check_err;
    bool no_wifi, no_mode;
    int cut_files;                       /* téléchargements coupés en route */
    bool bad_module, crash_module, bad_radio_file, mute;
    int flaps;                           /* la liaison saute pendant les fichiers */
    bool flap_check, flap_trial;         /* … pendant la recherche, pendant les preuves */
    bool no_proof;                       /* HTTPS cassé : il attend 20 min avant de se refuser lui-même */
    bool bt;                             /* Bluetooth allumé */
    bool lose_done, lose_line;
    int boots, checks, gets, asked;
} m;

static bool mode_key;                    /* fwupdate_mode */
static fwupdate_info_t fw;
static uint32_t fw_left;                 /* vérification puis installation */
static bool fw_busy;

static void event(const char *fmt, ...)
{
    char t[BL_MSG_MAX];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    CHECK(n < BL_MSG_MAX);               /* la vraie liaison couperait le message */
    if (verbose)
        printf("      %02d:%02d:%02d ← %s\n", (int)(utc / 3600 % 24), (int)(utc / 60 % 60), (int)(utc % 60), t);
    majauto_event(t);
}

static void module_boot(uint32_t s)
{
    if (m.up)
        majauto_link(false);
    m.up = false;
    m.job = J_NONE;
    m.boot_left = s;
    fw.phase = mode_key ? FWUP_STARTING : FWUP_OFF;
}

static void link_restored(void)
{
    m.up = true;
    majauto_link(true);
    m.hello_left = 2;
}

static void hello_second(void)
{
    if (m.hello_left && --m.hello_left == 0 && !m.mute) {
        /* fwupdate.c : un module qui se représente alors qu'il était à l'essai passe pour refusé,
         * jusqu'à ce qu'il se redise à l'essai */
        if (fw.modem_trial) {
            fw.modem_trial = false;
            fw.modem_refused = true;
            m.trial_word_left = 2;
        }
        event("HELLO bt_modem %s cablage A", m.version);
        if (!m.update_mode) {
            m.bt = true;                 /* le Bluetooth s'allume seul au démarrage, et le dit */
            event("BT ON Tuner 1975");
        }
    } else if (m.trial_word_left && --m.trial_word_left == 0 && m.trial_from[0]) {
        fw.modem_trial = true;
        fw.modem_refused = false;
    }
}

static void flap(void)
{
    majauto_link(false);
    link_restored();
}

void fwupdate_get(fwupdate_info_t *i) { *i = fw; }
bool fwupdate_busy(void) { return fw_busy; }
void fwupdate_mode(bool on)
{
    if (on == mode_key)
        return;
    mode_key = on;
    if (on) {
        fw.error[0] = fw.modem_new[0] = 0;
        fw.modem_trial = fw.modem_refused = false;
    }
    fw.phase = on ? FWUP_STARTING : FWUP_OFF;
    if (!on && m.trial_from[0]) {        /* arrêt du mode avant la preuve : l'ancienne version revient */
        strcpy(m.version, m.trial_from);
        m.trial_from[0] = 0;
    }
    m.update_mode = on;
    m.bt = !on;
    module_boot(5);
}

bool btlink_send(const char *c)
{
    if (verbose)
        printf("      %02d:%02d:%02d → %s\n", (int)(utc / 3600 % 24), (int)(utc / 60 % 60), (int)(utc % 60), c);
    CHECK(strlen(c) < BL_MSG_MAX);
    if (m.asleep || !m.up)
        return true;                     /* parti dans le vide */
    if (maj_version_newer("0.8.0", m.version)) {
        event("ERR commande inconnue");
        return true;
    }
    if (!strcmp(c, "BT OFF") || !strcmp(c, "BT ON")) {
        m.bt = c[4] == 'N';
        return true;
    }
    m.asked += !strcmp(c, "MAJ CHECK");
    if (m.job != J_NONE) {
        event("MAJ ERR BUSY");
    } else if (!strcmp(c, "MAJ CHECK")) {
        m.checks++;
        m.job = J_CHECK;
        m.job_left = 15;
    } else if (!strncmp(c, "MAJ GET ", 8)) {
        m.gets++;
        if (!m.update_mode) {
            event("MAJ ERR MODE");
        } else if (c[8] == 'M' && !maj_version_newer(m.pub_module, m.version)) {
            event("MAJ ERR OLD");
        } else if (c[8] == 'R' && !maj_version_newer(m.pub_radio, c + 10)) {
            event("MAJ ERR OLD");
        } else {
            m.job = c[8] == 'M' ? J_MODULE : J_RADIO;
            m.job_left = 20;
        }
    } else {
        CHECK(!"commande inconnue du module");
    }
    return true;
}

static void module_second(void)
{
    if (m.asleep)
        return;
    if (m.boot_left) {
        if (--m.boot_left == 0)
            link_restored();
        return;
    }
    if (!m.up)
        return;
    hello_second();
    /* mode mise à jour : Wi-Fi rejoint quelques secondes après le démarrage */
    if (mode_key && m.update_mode && fw.phase == FWUP_STARTING && !m.no_mode) {
        fw.no_wifi = m.no_wifi;
        if (!m.no_wifi)
            fw.phase = FWUP_READY;
        if (m.trial_from[0]) {
            fw.modem_trial = true;
            m.trial_left = m.no_proof ? 1200 : 12;
        }
    }
    if (m.flap_trial && m.trial_from[0] && m.trial_left == 6) {
        m.flap_trial = false;
        flap();
    }
    if (m.trial_from[0] && m.trial_left && --m.trial_left == 0) {
        if (m.bad_module || m.no_proof) {              /* sa preuve échoue : il remet l'ancienne */
            strcpy(m.version, m.trial_from);
            m.trial_from[0] = 0;
            fw.modem_trial = false;
            fw.modem_refused = true;
            module_boot(5);
            return;
        }
        m.trial_from[0] = 0;
        fw.modem_trial = false;
        strcpy(fw.modem_new, m.version);
    }
    if (m.job == J_NONE)
        return;
    if (m.job != J_CHECK && m.flaps && m.job_left == 10) {
        m.flaps--;                       /* la liaison saute un instant, le module n'a pas redémarré */
        flap();
    }
    if (m.job == J_CHECK && m.flap_check && m.job_left == 12) {
        m.flap_check = false;
        flap();
    }
    if (--m.job_left) {
        if (m.job == J_RADIO)
            fw.phase = m.job_left > 14 ? FWUP_PREPARING : FWUP_RECEIVING;
        return;
    }
    int job = m.job;
    m.job = J_NONE;
    if (job == J_CHECK) {
        if (m.check_err) {
            event("MAJ ERR %s", m.check_err);
            return;
        }
        event("MAJ R %s 1140248", m.pub_radio);
        if (!m.lose_line)
            event("MAJ M %s 1335808", m.pub_module);
        event("MAJ N= Recherche des mises à jour");
        event("MAJ N+  et autres détails");
        event("MAJ OK");
    } else if (m.cut_files) {
        m.cut_files--;
        fw.phase = FWUP_READY;
        if (job == J_RADIO)
            strcpy(fw.error, "envoi interrompu");
        event("MAJ ERR NET");
    } else if (job == J_MODULE) {
        if (!m.lose_done)
            event("MAJ DONE M");
        strcpy(m.trial_from, m.version);
        strcpy(m.version, m.pub_module);
        if (m.crash_module) {            /* elle plante : le chargeur remet l'ancienne, sans un mot */
            strcpy(m.version, m.trial_from);
            m.trial_from[0] = 0;
        }
        m.boots++;
        module_boot(m.crash_module ? 20 : 5);
    } else if (m.bad_radio_file) {
        fw.phase = FWUP_READY;
        strcpy(fw.error, "crc");
        event("MAJ ERR RADIO");
    } else {
        fw.phase = FWUP_SAVING;
        fw_left = 8;
    }
}

/* ---------------------------------------------------------------- une seconde de la vie du poste */

static bool rang_lost;                   /* la radio a redémarré alors qu'un réveil sonnait, ou qu'un rappel attendait */
static bool worked_while_used;           /* le poste a entrepris quelque chose de lui-même alors qu'on s'en servait */

static bool second(void)                 /* true : la radio vient de redémarrer pour s'installer */
{
    utc++;
    /* la veille coupe le module, sauf si l'on en a besoin : power.c */
    bool sleep = mode == APP_STANDBY && app_idle_ms() > 20000 && !majauto_hold() && !mode_key && !phone;
    if (sleep && !m.asleep) {
        m.asleep = true;
        if (m.up)
            majauto_link(false);
        m.up = false;
        m.job = J_NONE;
    } else if (!sleep && m.asleep) {
        m.asleep = false;
        m.bt = true;
        module_boot(3);
    }
    module_second();
    if (fw.phase == FWUP_SAVING && fw_left && --fw_left == 0)
        fw.phase = FWUP_INSTALLING;
    if (fw.phase == FWUP_INSTALLING && !app_restart_unwelcome()) {    /* fwupdate_defer() */
        strcpy(radio_version, m.pub_radio);
        radio_reboots++;
        rang_lost |= mode == APP_RINGING || snooze_utc;
        return true;
    }
    if (!sleep) {
        now_ms += 1000;
    } else if (utc % 15) {
        slept_ms += 1000;
        return false;                    /* en Stop : rien ne tourne */
    } else {
        now_ms += 200;
        slept_ms += 800;
    }
    bool before = majauto_hold();
    majauto_tick();
    if (!before && majauto_hold() && mode != APP_STANDBY)
        worked_while_used = true;
    return false;
}

static bool run(uint32_t s)
{
    while (s--)
        if (second())
            return true;
    return false;
}

static int64_t at(int day, int h, int min) { return (int64_t)20800 * 86400 + day * 86400 + h * 3600 + min * 60; }

static majauto_info_t info(void)
{
    majauto_info_t i;
    majauto_get(&i);
    return i;
}

/* majauto.c garde son état d'une scène à l'autre : il est remis à neuf par son fichier d'essai */
void majauto_test_reset(void);

static void begin(const char *name, int hour)
{
    scene = name;
    if (verbose)
        printf("\n== %s\n", name);
    memset(&m, 0, sizeof m);
    memset(&fw, 0, sizeof fw);
    memset(&set, 0, sizeof set);
    strcpy(m.version, "0.8.0");
    strcpy(m.pub_module, "0.8.0");
    strcpy(m.pub_radio, "0.9.0");
    strcpy(radio_version, "0.9.0");
    mode_key = fw_busy = replay_on = phone = worked_while_used = false;
    mode = APP_STANDBY;
    alarm_utc = snooze_utc = 0;
    rang_lost = false;
    timer_s = 0;
    clock_ok = true;
    radio_reboots = 0;
    now_ms = 5000;
    touched_ms = 0;
    utc = at(0, hour, 0);
    slept_ms = 0;
    no_night = false;
    m.bt = true;
    majauto_test_reset();
    module_boot(3);
}

/* La carte repart : seuls les réglages, l'heure et le module restent */
static void restart_radio(void)
{
    majauto_test_reset();
    memset(&fw, 0, sizeof fw);
    mode_key = m.update_mode = m.asleep = false;
    m.bt = true;
    radio_reboots = 0;
    module_boot(3);
}

/* Au repos, sans rien laisser derrière soi */
static void check_rest(void)
{
    CHECK(!majauto_hold());
    CHECK(!mode_key);
    CHECK(!worked_while_used);
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    majauto_info_t i;

    begin("à jour : une recherche par jour, la journée", 8);
    run(3600);
    i = info();
    CHECK(m.checks == 1 && i.checked_utc && !i.radio_new && !i.module_new && !i.error[0]);
    CHECK(!strcmp(i.note, "Recherche des mises à jour et autres détails"));
    run(3 * 86400);
    CHECK(m.checks == 4 && m.gets == 0 && m.asked == 4);     /* une seule demande à chaque fois */
    check_rest();

    begin("la nuit, on attend le matin", 23);
    run(7 * 3600);
    CHECK(m.checks == 0);
    run(2 * 3600);
    CHECK(m.checks == 1);
    check_rest();

    begin("recherche quotidienne désactivée", 9);
    set.maj_manual = 1;
    run(2 * 86400);
    CHECK(m.checks == 0);
    majauto_check();
    run(60);
    CHECK(m.checks == 1 && info().checked_utc);

    begin("heure inconnue : rien de soi-même", 9);
    clock_ok = false;
    run(86400);
    CHECK(m.checks == 0);

    begin("poste en marche toute la journée : rien", 9);
    mode = APP_RADIO;
    run(10 * 3600);
    CHECK(m.checks == 0);
    mode = APP_STANDBY;
    touched_ms = platform_uptime_ms();
    run(50);
    CHECK(m.checks == 0);
    run(60);
    CHECK(m.checks == 1);
    check_rest();

    begin("téléphone, minuteur, réveil proche : rien", 9);
    phone = true;
    run(1800);
    phone = false;
    timer_s = 60;
    run(1800);
    timer_s = 0;
    alarm_utc = utc + 600;
    run(500);
    CHECK(m.checks == 0);
    alarm_utc = 0;
    run(60);
    CHECK(m.checks == 1);

    begin("nouvelle version : annoncée, pas installée sans accord", 9);
    strcpy(m.pub_radio, "0.10.0");
    run(5 * 86400);
    i = info();
    CHECK(i.radio_new && !i.module_new && !strcmp(i.radio_version, "0.10.0"));
    CHECK(m.gets == 0 && !radio_reboots);
    check_rest();

    begin("installation demandée : module puis radio", 9);
    mode = APP_RADIO;                    /* l'utilisateur est devant */
    strcpy(m.pub_radio, "0.9.1");
    strcpy(m.pub_module, "0.8.1");
    majauto_install();                   /* sans recherche préalable : elle se fait d'abord */
    CHECK(run(600));
    CHECK(m.checks == 1 && m.boots == 1 && !strcmp(m.version, "0.8.1") && !strcmp(radio_version, "0.9.1"));

    begin("module seul", 9);
    strcpy(m.pub_module, "0.8.1");
    majauto_check();
    run(30);
    CHECK(info().module_new && !info().radio_new);
    majauto_install();
    run(300);
    CHECK(!strcmp(m.version, "0.8.1") && !radio_reboots && !info().error[0] && !info().module_new);
    check_rest();

    begin("installation automatique", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    strcpy(m.pub_module, "0.8.1");
    CHECK(run(3600));
    CHECK(!strcmp(m.version, "0.8.1") && !strcmp(radio_version, "0.9.1") && !worked_while_used);

    begin("automatique, mais trouvée le soir : le lendemain matin", 21);
    set.maj_auto = 1;
    utc = at(0, 21, 40);                 /* la nuit commence à 22 h : le poste ne doit pas redémarrer si tard */
    strcpy(m.pub_radio, "0.9.1");
    run(8 * 3600);
    CHECK(m.checks == 1 && m.gets == 0 && !mode_key && !radio_reboots);
    CHECK(run(4 * 3600));

    begin("automatique : réveil dans vingt minutes", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    alarm_utc = utc + 1200;
    run(1000);
    CHECK(m.checks == 1 && m.gets == 0);

    begin("automatique : on rallume la radio pendant le téléchargement", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    for (int k = 0; k < 3600 && fw.phase != FWUP_RECEIVING; k++)
        second();
    CHECK(fw.phase == FWUP_RECEIVING);
    mode = APP_RADIO;
    touched_ms = platform_uptime_ms();
    run(3 * 3600);
    CHECK(!radio_reboots && set.maj_tries == 0 && !mode_key && !majauto_hold());
    mode = APP_STANDBY;
    touched_ms = platform_uptime_ms();
    run(3600);
    CHECK(!radio_reboots);               /* une fois par jour */
    CHECK(run(86400));                   /* le lendemain, elle se fait */
    CHECK(!worked_while_used);

    begin("automatique : on rallume pendant les preuves du module", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    strcpy(m.pub_module, "0.8.1");
    for (int k = 0; k < 3600 && !fw.modem_trial; k++)
        second();
    CHECK(fw.modem_trial);
    mode = APP_RADIO;
    run(600);
    CHECK(!strcmp(m.version, "0.8.1") && !radio_reboots);    /* le module finit, la radio attend */
    check_rest();

    begin("pas de Wi-Fi réglé : une fois par jour, sans insister", 9);
    m.check_err = "NOWIFI";
    run(86400);
    CHECK(m.checks == 1 || m.checks == 2);
    CHECK(strstr(info().error, "Wi-Fi"));
    check_rest();

    begin("GitHub injoignable : toutes les deux heures", 8);
    m.check_err = "NET";
    run(10 * 3600);
    CHECK(m.checks >= 4 && m.checks <= 6);
    m.check_err = NULL;
    run(2 * 3600 + 200);
    CHECK(info().checked_utc && !info().error[0]);
    check_rest();

    begin("signature refusée", 9);
    m.check_err = "SIGN";
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    run(86400);
    CHECK(m.gets == 0 && strstr(info().error, "signature"));

    begin("réponse incomplète : rien n'est cru", 9);
    m.lose_line = true;
    strcpy(m.pub_radio, "0.9.1");
    set.maj_auto = 1;
    run(3600);
    CHECK(!info().radio_new && info().error[0] && m.gets == 0);

    begin("module ancien", 9);
    strcpy(m.version, "0.7.1");
    majauto_check();
    run(60);
    CHECK(info().old_modem && strstr(info().error, "page web") && m.checks == 0);
    run(86400 / 2);
    check_rest();

    begin("module muet", 9);
    m.mute = true;
    majauto_check();
    run(120);
    CHECK(info().error[0]);
    check_rest();

    begin("téléchargements coupés deux fois, puis bons", 9);
    strcpy(m.pub_radio, "0.9.1");
    m.cut_files = 2;
    majauto_install();
    CHECK(run(900));

    begin("téléchargements toujours coupés", 9);
    strcpy(m.pub_radio, "0.9.1");
    m.cut_files = 99;
    majauto_install();
    run(900);
    CHECK(!radio_reboots && info().error[0] && m.gets == 3);
    check_rest();

    begin("la liaison saute pendant les deux fichiers", 9);
    strcpy(m.pub_radio, "0.9.1");
    strcpy(m.pub_module, "0.8.1");
    m.flaps = 2;
    majauto_install();
    CHECK(run(900));
    CHECK(!strcmp(m.version, "0.8.1") && m.boots == 1);

    begin("« MAJ DONE » perdu", 9);
    strcpy(m.pub_module, "0.8.1");
    m.lose_done = true;
    majauto_install();
    run(600);
    CHECK(!strcmp(m.version, "0.8.1") && !info().error[0]);
    check_rest();

    begin("le module refuse sa nouvelle version : pas d'acharnement", 9);
    set.maj_auto = 1;
    strcpy(m.pub_module, "0.8.1");
    strcpy(m.pub_radio, "0.9.1");
    m.bad_module = true;
    run(6 * 86400);
    CHECK(m.boots == 1 && !strcmp(m.version, "0.8.0") && !radio_reboots && set.maj_tries == 3);
    check_rest();
    strcpy(m.pub_module, "0.8.2");       /* version corrigée */
    m.bad_module = false;
    CHECK(run(2 * 86400));
    CHECK(!strcmp(m.version, "0.8.2") && !strcmp(radio_version, "0.9.1"));

    begin("la nouvelle version du module plante", 9);
    set.maj_auto = 1;
    strcpy(m.pub_module, "0.8.1");
    m.crash_module = true;
    run(6 * 86400);
    CHECK(m.boots == 1 && !strcmp(m.version, "0.8.0") && strstr(info().error, "ne démarre pas"));
    check_rest();

    begin("la radio refuse le fichier", 9);
    strcpy(m.pub_radio, "0.9.1");
    m.bad_radio_file = true;
    majauto_install();
    run(900);
    CHECK(!radio_reboots && strstr(info().error, "crc"));
    check_rest();

    begin("version de la radio remise par le chargeur : plus d'essai d'office", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    CHECK(run(3600));
    CHECK(set.maj_tries == 1);
    strcpy(radio_version, "0.9.0");      /* elle n'a pas tenu : le chargeur a remis l'ancienne */
    restart_radio();
    fw.result = FWUP_REFUSED;
    fw.news = 1;
    run(5 * 86400);
    CHECK(!radio_reboots && set.maj_tries == 3 && info().radio_new);

    begin("elle redémarre le poste sans jamais s'installer : trois essais", 9);
    set.maj_auto = 1;
    strcpy(m.pub_radio, "0.9.1");
    int reboots = 0;
    for (int d = 0; d < 8; d++) {
        if (run(86400)) {
            reboots++;
            strcpy(radio_version, "0.9.0");
            restart_radio();
        }
    }
    CHECK(reboots == 3);

    begin("le mode ne démarre pas", 9);
    strcpy(m.pub_radio, "0.9.1");
    m.no_mode = true;
    majauto_install();
    run(400);
    CHECK(info().error[0]);
    check_rest();

    begin("abandon demandé", 9);
    strcpy(m.pub_radio, "0.9.1");
    majauto_install();
    for (int k = 0; k < 600 && fw.phase != FWUP_RECEIVING; k++)
        second();
    CHECK(info().can_cancel);
    majauto_cancel();
    run(600);
    CHECK(!radio_reboots && !info().error[0] && info().radio_new);
    check_rest();

    begin("la liaison saute pendant la recherche", 9);
    m.flap_check = true;
    majauto_check();
    run(60);
    CHECK(info().checked_utc && !info().error[0] && m.checks == 1 && m.asked == 2);

    begin("la liaison saute pendant les preuves du module", 9);
    strcpy(m.pub_module, "0.8.1");
    m.flap_trial = true;
    majauto_install();
    run(600);
    CHECK(!strcmp(m.version, "0.8.1") && !info().error[0] && set.maj_tries == 0);
    check_rest();

    begin("module dont la preuve n'aboutit jamais : la radio se met à jour sans lui, trois essais en tout", 9);
    set.maj_auto = 1;
    strcpy(m.pub_module, "0.8.1");
    strcpy(m.pub_radio, "0.9.1");
    m.no_proof = true;
    run(40000);
    CHECK(m.boots == 1 && !strcmp(m.version, "0.8.0") && !radio_reboots && set.maj_tries == 1);
    CHECK(strstr(info().error, "confirmé"));
    check_rest();
    CHECK(run(2 * 86400));               /* le lendemain : la radio seule */
    CHECK(m.boots == 1 && !strcmp(radio_version, "0.9.1"));
    restart_radio();
    run(8 * 86400);
    CHECK(m.boots <= 3 && set.maj_tries == 3 && !strcmp(m.version, "0.8.0"));
    check_rest();

    begin("module refusé, puis installation demandée : il est laissé de côté", 9);
    strcpy(m.pub_module, "0.8.1");
    strcpy(m.pub_radio, "0.9.1");
    m.bad_module = true;
    majauto_install();
    run(600);
    CHECK(m.boots == 1 && info().error[0] && !radio_reboots);
    majauto_install();
    CHECK(run(600));
    CHECK(m.boots == 1 && !strcmp(radio_version, "0.9.1"));

    begin("nouvelle publication entre la recherche et l'installation", 9);
    strcpy(m.pub_module, "0.8.1");
    strcpy(m.pub_radio, "0.9.1");
    majauto_check();
    run(60);
    strcpy(m.pub_module, "0.8.2");
    strcpy(m.pub_radio, "0.9.2");
    majauto_install();
    CHECK(run(600));
    CHECK(!strcmp(m.version, "0.8.2") && !strcmp(radio_version, "0.9.2"));

    begin("demandée juste avant un réveil : refusée", 6);
    strcpy(m.pub_radio, "0.9.1");
    alarm_utc = utc + 7 * 60;
    majauto_install();
    run(400);
    CHECK(!m.gets && !mode_key && strstr(info().error, "trop proche"));

    begin("un rappel se prépare pendant l'installation demandée : abandonnée", 9);
    strcpy(m.pub_radio, "0.9.1");
    majauto_install();
    for (int k = 0; k < 600 && fw.phase != FWUP_RECEIVING; k++)
        second();
    snooze_utc = utc + 240;
    run(300);
    CHECK(!radio_reboots && !rang_lost && strstr(info().error, "trop proche"));
    check_rest();

    begin("le réveil sonne alors que tout est prêt : le redémarrage attend", 9);
    strcpy(m.pub_radio, "0.9.1");
    majauto_install();
    for (int k = 0; k < 600 && fw.phase != FWUP_SAVING; k++)
        second();
    mode = APP_RINGING;
    run(900);
    CHECK(!radio_reboots && strstr(info().step, "attend"));
    mode = APP_STANDBY;
    snooze_utc = utc + 540;
    run(600);
    CHECK(!radio_reboots);
    snooze_utc = 0;
    CHECK(run(10) && !rang_lost);

    begin("aucune nuit réglée : de 9 h à 20 h", 0);
    no_night = true;
    run(9 * 3600 - 60);
    CHECK(m.checks == 0);
    run(1800);
    CHECK(m.checks == 1);

    begin("recherche de soi-même : le Bluetooth reste coupé, et revient avec l'utilisateur", 9);
    for (int k = 0; k < 3600 && !m.checks; k++)
        second();
    run(4);
    CHECK(majauto_hold() && !m.bt);
    mode = APP_RADIO;
    touched_ms = platform_uptime_ms();
    run(30);
    CHECK(!majauto_hold() && m.bt);

    begin("recherche demandée : on ne touche pas au Bluetooth", 9);
    mode = APP_RADIO;
    run(10);
    majauto_check();
    run(6);
    CHECK(majauto_hold() && m.bt);

    printf("majauto : %d contrôles, %d échecs\n", checks, fails);
    return fails != 0;
}
