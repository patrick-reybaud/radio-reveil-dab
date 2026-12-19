/* Réglage du Wi-Fi depuis l'écran de la radio, essayé sur le poste.
 *
 * D'un côté le vrai code de la radio (firmware/App/bt/wifictl.c), de l'autre le vrai assemblage du
 * modem (esp32/main/wcfg.c), habillé comme esp32/main/wifi.c le fait. Entre les deux, une liaison
 * qui a les limites de la vraie : 47 caractères par message, une file de 8, et des messages qui se
 * perdent. Ce qui est vérifié : le modem n'enregistre jamais autre chose que ce qui a été saisi, au
 * caractère près, et la radio finit toujours par savoir ce qu'il en est.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "btlink_proto.h"
#include "wcfg.h"
#include "wifictl.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); fails++; } } while (0)

/* ---------------------------------------------------------------- temps et liaison */

static uint32_t now_ms = 1000;
uint32_t platform_millis(void) { return now_ms; }

#define QUEUE 8
static char queue[QUEUE][BL_MSG_MAX];
static int q_len;
static bool link_absent;
static int q_room = QUEUE;           /* places laissées par les autres modules */
static int sent_total, drop_at = -1; /* numéro du message à perdre, -1 : aucun */
static int drop_event_at = -1, events_total;
static bool saw_secret_too_long;

bool btlink_send(const char *text)
{
    if (strlen(text) >= BL_MSG_MAX)
        saw_secret_too_long = true;  /* un message trop long serait tronqué par la vraie liaison */
    if (link_absent || q_len >= q_room)
        return false;
    snprintf(queue[q_len++], BL_MSG_MAX, "%s", text);
    return true;
}

/* ---------------------------------------------------------------- faux modem */

static wcfg_t cfg;
static char saved_ssid[33], saved_pass[65];
static int saves;
static bool modem_old, has_key = true, modem_connected;
static const char *right_pass = "";  /* mot de passe du vrai réseau */
static const char *net_name = "";    /* réseau qui existe */
static uint32_t join_due;
static char want_ssid[33], want_pass[65];   /* ce que l'écran a demandé */

static void event(const char *fmt, ...)
{
    char m[BL_MSG_MAX];              /* comme link_event() : 47 caractères, le reste est coupé */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    if (events_total++ == drop_event_at)
        return;
    wifictl_event(m);
}

static void scan_events(void)
{
    static const struct { int rssi, secure; const char *ssid; } ap[] = {
        {-41, 1, "Livebox-7A3C"}, {-55, 1, "Réseau de l'atelier du fond de la cour"}, {-67, 0, "Invités"},
        {-70, 1, " espaces autour "}, {-88, 1, "0123456789abcdef0123456789abcdef"},
    };
    for (unsigned i = 0; i < sizeof ap / sizeof ap[0]; i++)
        event("WFOUND %d %d %.32s", ap[i].rssi, ap[i].secure, ap[i].ssid);
    event("WSCAN END %u", (unsigned)(sizeof ap / sizeof ap[0]));
}

static void modem_command(const char *cmd)
{
    const char *why;
    if (modem_old) {
        event("ERR commande inconnue");
        return;
    }
    if (!strcmp(cmd, "WSTAT")) {
        if (saved_ssid[0])
            event("WCFG 1 %s", saved_ssid);
        else
            event("WCFG 0");
        event("WKEY %d", has_key);
        event(modem_connected ? "NET STA 192.168.1.42" : "NET OFF");
        return;
    }
    if (!strcmp(cmd, "WSCAN")) {
        scan_events();
        return;
    }
    if (!strcmp(cmd, "WJOIN")) {
        join_due = now_ms + 2000;
        return;
    }
    switch (wcfg_command(&cfg, cmd, &why)) {
    case WCFG_NOT_MINE:
        event("ERR commande inconnue");
        break;
    case WCFG_MORE:
        break;
    case WCFG_BAD:
        event("WSET ERR %s", why);
        break;
    case WCFG_FORGET:
        saved_ssid[0] = saved_pass[0] = 0;
        modem_connected = false;
        event("WSET OK");
        event("WCFG 0");
        break;
    case WCFG_SAVE:
        /* jamais autre chose que ce qui a été saisi */
        CHECK(!strcmp(cfg.ssid, want_ssid) && !strcmp(cfg.pass, want_pass));
        snprintf(saved_ssid, sizeof saved_ssid, "%s", cfg.ssid);
        snprintf(saved_pass, sizeof saved_pass, "%s", cfg.pass);
        saves++;
        event("WSET OK");
        event("WCFG 1 %s", saved_ssid);
        join_due = now_ms + 2000;
        break;
    }
}

static void modem_tick(void)
{
    if (join_due && now_ms >= join_due) {
        join_due = 0;
        modem_connected = false;
        if (!saved_ssid[0])
            event("WJOIN FAIL AUCUN");
        else if (strcmp(saved_ssid, net_name))
            event("WJOIN FAIL ABSENT");
        else if (strcmp(saved_pass, right_pass))
            event("WJOIN FAIL PASS");
        else {
            modem_connected = true;
            event("WJOIN OK 192.168.1.42");
        }
    }
}

/* Messages en route vers un modem lent à les prendre */
static struct { char m[BL_MSG_MAX]; uint32_t due; } lag[32];
static int lag_len;
static uint32_t modem_lag;           /* retard du modem, en ms */

/* Dix millisecondes de vie des deux cartes : la radio envoie un message par échange */
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        now_ms += 10;
        wifictl_poll();
        if (q_len) {
            char m[BL_MSG_MAX];
            memcpy(m, queue[0], sizeof m);
            memmove(queue[0], queue[1], sizeof queue[0] * (size_t)(QUEUE - 1));
            q_len--;
            if (sent_total++ != drop_at && lag_len < 32) {
                memcpy(lag[lag_len].m, m, sizeof m);
                lag[lag_len++].due = now_ms + modem_lag;
            }
        }
        while (lag_len && lag[0].due <= now_ms) {
            char m[BL_MSG_MAX];
            memcpy(m, lag[0].m, sizeof m);
            memmove(&lag[0], &lag[1], sizeof lag[0] * (size_t)(--lag_len));
            modem_command(m);
        }
        modem_tick();
    }
}

static wifictl_status_t s;

static void reset(void)
{
    uint32_t keep = modem_lag;
    modem_lag = 0;
    run(100);
    q_len = lag_len = 0;
    join_due = 0;
    wifictl_link(false);
    wifictl_link(true);
    run(200);
    wifictl_job_clear();
    drop_at = drop_event_at = -1;
    modem_lag = keep;
}

/* Saisit un réseau et attend la fin ; retourne l'état final */
static wifictl_job_t join(const char *ssid, const char *pass, uint32_t ms)
{
    snprintf(want_ssid, sizeof want_ssid, "%s", ssid);
    snprintf(want_pass, sizeof want_pass, "%s", pass);
    wifictl_join(ssid, pass);
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_SENDING);
    run(ms);
    wifictl_get(&s);
    return s.job;
}

int main(void)
{
    wifictl_ap_t ap[WIFICTL_FOUND_MAX];

    printf("état du module\n");
    wifictl_link(true);
    wifictl_get(&s);
    CHECK(s.modem && !s.supported && s.asking);
    run(200);
    wifictl_get(&s);
    CHECK(s.supported && !s.ssid[0] && s.rf_key && s.net == WIFICTL_NET_OFF && !s.asking);

    printf("réseau ordinaire\n");
    net_name = "Livebox-7A3C", right_pass = "motdepasse-123";
    CHECK(join("Livebox-7A3C", "motdepasse-123", 5000) == WIFICTL_JOB_OK);
    CHECK(!strcmp(saved_ssid, "Livebox-7A3C") && !strcmp(saved_pass, "motdepasse-123") && saves == 1);
    CHECK(s.net == WIFICTL_NET_ON && !strcmp(s.ip, "192.168.1.42") && !strcmp(s.ssid, "Livebox-7A3C"));
    wifictl_job_clear();
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_NONE);

    printf("noms et mots de passe aux limites\n");
    /* 32 octets avec espaces et accents ; 63 caractères avec espaces au début, à la fin, signes */
    static const char long_ssid[] = "Réseau 2e étage, côté rue ! ";
    static const char long_pass[] = "  \"mot\\de%passe\" très long, avec des espaces et 63 signes !!  ";
    static const char pass64[] = "0123456789ABCDEF0123456789abcdef0123456789ABCDEF0123456789abcdef";
    CHECK(strlen(long_ssid) == 32 && strlen(long_pass) == 63 && strlen(pass64) == 64);
    net_name = long_ssid, right_pass = long_pass;
    CHECK(join(long_ssid, long_pass, 5000) == WIFICTL_JOB_OK);
    CHECK(!strcmp(saved_ssid, long_ssid) && !strcmp(saved_pass, long_pass) && !strcmp(s.ssid, long_ssid));
    right_pass = pass64;
    CHECK(join(long_ssid, pass64, 5000) == WIFICTL_JOB_OK && !strcmp(saved_pass, pass64));
    net_name = "Invités", right_pass = "";
    CHECK(join("Invités", "", 5000) == WIFICTL_JOB_OK && !saved_pass[0] && !strcmp(saved_ssid, "Invités"));
    CHECK(!saw_secret_too_long);

    printf("mot de passe refusé, réseau absent\n");
    net_name = "Livebox-7A3C", right_pass = "le-bon-mot";
    CHECK(join("Livebox-7A3C", "un-mauvais-mot", 5000) == WIFICTL_JOB_FAILED);
    CHECK(s.job_error && strstr(s.job_error, "Mot de passe") && s.net == WIFICTL_NET_FAILED && !s.ip[0]);
    CHECK(join("Autre-Box", "le-bon-mot", 5000) == WIFICTL_JOB_FAILED && strstr(s.job_error, "introuvable"));
    CHECK(join("Livebox-7A3C", "le-bon-mot", 5000) == WIFICTL_JOB_OK);

    printf("un message perdu, à chaque place tour à tour\n");
    net_name = long_ssid, right_pass = long_pass;
    for (int lost = 0; lost < 4; lost++) {       /* S, P, P, GO */
        reset();
        int before = saves;
        drop_at = sent_total + lost;
        CHECK(join(long_ssid, long_pass, 12000) == WIFICTL_JOB_OK);
        CHECK(saves == before + 1 && !strcmp(saved_pass, long_pass));
    }
    /* la réponse « WSET OK » perdue : la radio renvoie, le modem enregistre deux fois la même chose */
    reset();
    drop_event_at = events_total;
    CHECK(join(long_ssid, long_pass, 12000) == WIFICTL_JOB_OK && !strcmp(saved_pass, long_pass));

    printf("modem lent : la réponse arrive quand la radio allait renvoyer\n");
    /* Le renvoi ne doit pas partir après la réponse : le mot de passe, effacé entre-temps, serait
     * remplacé dans le modem par un mot de passe vide. */
    for (modem_lag = 2900; modem_lag <= 3100; modem_lag += 10) {
        reset();
        net_name = long_ssid, right_pass = long_pass;
        CHECK(join(long_ssid, long_pass, 15000) == WIFICTL_JOB_OK);
        CHECK(!strcmp(saved_pass, long_pass) && !strcmp(saved_ssid, long_ssid));
        run(8000);                               /* et rien ne vient le défaire ensuite */
        CHECK(!strcmp(saved_pass, long_pass));
    }
    modem_lag = 0;

    printf("file d'envoi encombrée, puis libre\n");
    reset();
    q_room = 2;                                  /* les autres modules occupent la file */
    snprintf(want_ssid, sizeof want_ssid, "%s", long_ssid);
    snprintf(want_pass, sizeof want_pass, "%s", long_pass);
    wifictl_join(long_ssid, long_pass);
    run(1000);
    q_room = QUEUE;
    run(12000);
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_OK && !strcmp(saved_pass, long_pass));

    printf("module muet, liaison perdue\n");
    reset();
    drop_at = -1;
    link_absent = true;
    CHECK(join("Livebox-7A3C", "le-bon-mot", 15000) == WIFICTL_JOB_FAILED && strstr(s.job_error, "ne répond pas"));
    link_absent = false;
    reset();
    net_name = "Livebox-7A3C", right_pass = "le-bon-mot";
    snprintf(want_ssid, sizeof want_ssid, "Livebox-7A3C");
    snprintf(want_pass, sizeof want_pass, "le-bon-mot");
    wifictl_join("Livebox-7A3C", "le-bon-mot");
    run(300);
    wifictl_link(false);
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_FAILED && !s.modem && strstr(s.job_error, "perdue"));
    reset();

    printf("recherche des réseaux\n");
    wifictl_scan();
    wifictl_get(&s);
    CHECK(s.scanning && s.found == 0);
    run(300);
    wifictl_get(&s);
    int n = wifictl_found_list(ap, WIFICTL_FOUND_MAX);
    CHECK(!s.scanning && !s.scan_failed && s.found == 5 && n == 5);
    CHECK(!strcmp(ap[0].ssid, "Livebox-7A3C") && ap[0].rssi == -41 && ap[0].secure);
    CHECK(strlen(ap[1].ssid) <= 32 && !strncmp(ap[1].ssid, "Réseau de l'atelier", 20));    /* nom coupé à 32 octets par le modem */
    CHECK(!strcmp(ap[2].ssid, "Invités") && !ap[2].secure);
    CHECK(!strcmp(ap[3].ssid, " espaces autour "));          /* le nom est rendu tel quel */
    CHECK(!strcmp(ap[4].ssid, "0123456789abcdef0123456789abcdef") && ap[4].rssi == -88);
    /* sans réponse : la recherche ne reste pas en cours pour toujours */
    link_absent = true;
    wifictl_scan();
    wifictl_get(&s);
    CHECK(!s.scanning && s.scan_failed);
    link_absent = false;
    drop_at = sent_total;
    wifictl_scan();
    run(25000);
    wifictl_get(&s);
    CHECK(!s.scanning && s.scan_failed && s.found == 0);

    printf("essai du réseau enregistré, oubli\n");
    reset();
    wifictl_test();
    run(3000);
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_OK && s.net == WIFICTL_NET_ON);
    wifictl_job_clear();
    wifictl_forget();
    run(300);
    wifictl_get(&s);
    CHECK(!s.ssid[0] && !saved_ssid[0] && s.net == WIFICTL_NET_OFF && s.job == WIFICTL_JOB_NONE);
    wifictl_test();
    run(3000);
    wifictl_get(&s);
    CHECK(s.job == WIFICTL_JOB_FAILED && strstr(s.job_error, "Aucun réseau"));

    printf("annonces du module en marche\n");
    wifictl_event("NET STA 192.168.1.7");
    wifictl_get(&s);
    CHECK(s.net == WIFICTL_NET_ON && !strcmp(s.ip, "192.168.1.7"));
    wifictl_event("NET STA ECHEC");
    wifictl_get(&s);
    CHECK(s.net == WIFICTL_NET_FAILED && !s.ip[0]);
    wifictl_event("UPDATE STA 10.0.0.12");
    wifictl_get(&s);
    CHECK(s.net == WIFICTL_NET_ON && !strcmp(s.ip, "10.0.0.12"));
    wifictl_event("NET OFF");
    wifictl_event("WKEY 0");
    wifictl_get(&s);
    CHECK(s.net == WIFICTL_NET_OFF && !s.rf_key);
    uint32_t seq = s.seq;
    wifictl_event("SPK ON");                    /* ce qui ne le regarde pas ne le dérange pas */
    wifictl_event("WFOUND");
    wifictl_event("WFOUND -50");
    wifictl_event("WFOUND -50 1 ");
    wifictl_get(&s);
    CHECK(s.seq <= seq + 3 && s.found == 0);

    printf("module d'avant la version 0.7.0\n");
    modem_old = true;
    reset();
    run(3000);
    wifictl_get(&s);
    CHECK(s.modem && !s.supported && !s.asking);
    CHECK(join("Livebox-7A3C", "le-bon-mot", 15000) == WIFICTL_JOB_FAILED && saves > 0 && !saved_ssid[0]);

    /* le vrai assemblage du modem, cas à part */
    printf("assemblage côté module\n");
    wcfg_t w = {0};
    const char *why;
    CHECK(wcfg_command(&w, "WSTAT", &why) == WCFG_NOT_MINE && wcfg_command(&w, "WSETX", &why) == WCFG_NOT_MINE);
    CHECK(wcfg_command(&w, "WSET P abc", &why) == WCFG_BAD);                 /* sans début */
    CHECK(wcfg_command(&w, "WSET GO 1 3 0000", &why) == WCFG_BAD);
    CHECK(wcfg_command(&w, "WSET S ", &why) == WCFG_BAD);                    /* nom vide */
    CHECK(wcfg_command(&w, "WSET S 0123456789abcdef0123456789abcdefX", &why) == WCFG_BAD);
    CHECK(wcfg_command(&w, "WSET S a", &why) == WCFG_MORE);
    CHECK(wcfg_command(&w, "WSET P 0123456789012345678901234567890123456789", &why) == WCFG_MORE);
    CHECK(wcfg_command(&w, "WSET P 0123456789012345678901234567890123456789", &why) == WCFG_BAD && !strcmp(why, "LONG"));
    CHECK(!w.ssid[0] && !w.pass[0]);                                         /* rien n'est gardé */
    CHECK(wcfg_command(&w, "WSET S a", &why) == WCFG_MORE && wcfg_command(&w, "WSET P bcd", &why) == WCFG_MORE);
    char go[BL_MSG_MAX];
    snprintf(go, sizeof go, "WSET GO 1 3 %04x", (unsigned)(wcfg_crc("a", "bcd") ^ 1u));
    CHECK(wcfg_command(&w, go, &why) == WCFG_BAD && !strcmp(why, "INCOMPLET")); /* un caractère abîmé */
    CHECK(wcfg_command(&w, "WSET S a", &why) == WCFG_MORE && wcfg_command(&w, "WSET P bcd", &why) == WCFG_MORE);
    snprintf(go, sizeof go, "WSET GO 1 3 %04x", wcfg_crc("a", "bcd"));
    CHECK(wcfg_command(&w, go, &why) == WCFG_SAVE && !strcmp(w.ssid, "a") && !strcmp(w.pass, "bcd"));
    CHECK(wcfg_command(&w, go, &why) == WCFG_BAD);                           /* rejoué : refusé */
    CHECK(wcfg_command(&w, "WSET S -", &why) == WCFG_MORE && !strcmp(w.ssid, "-"));   /* un réseau nommé « - » */
    CHECK(wcfg_command(&w, "WSET -", &why) == WCFG_FORGET && !w.ssid[0]);
    CHECK(wcfg_command(&w, "WSET X", &why) == WCFG_BAD);

    printf(fails ? "Wi-Fi : %d échecs\n" : "Wi-Fi : tout passe\n", fails);
    return fails != 0;
}
