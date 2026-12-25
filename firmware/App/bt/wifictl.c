#include "wifictl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "btlink.h"
#include "btlink_proto.h"
#include "platform.h"
#include "task.h"

#define PART_MAX 40              /* caractères du mot de passe par message (WCFG_PART_MAX du modem) */
#define SEND_TRIES 3
#define SEND_MS 3000             /* sans réponse à l'envoi : on recommence */
#define RESEND_MS 600            /* après un refus : le temps que les messages déjà partis soient passés */
#define JOIN_MS 45000            /* le modem s'accorde 30 s pour rejoindre le réseau */
#define SCAN_MS 20000
#define ASK_MS 2500              /* un modem ancien ne répond pas à « WSTAT » */

/* État écrit par la tâche de liaison (événements du modem), lu par la tâche UI : copié sous
 * section critique, il est petit. */
static wifictl_status_t st;
static wifictl_ap_t found[WIFICTL_FOUND_MAX];
static int n_found;

/* Réglage en cours. Le mot de passe ne reste ici que le temps de l'envoi. */
static char want_ssid[WIFICTL_SSID_MAX + 1], want_pass[WIFICTL_PASS_MAX + 1];
static bool send_due;
static int tries;
static uint32_t job_ms, scan_ms, ask_ms;
static uint32_t resend_ms;       /* heure du nouvel envoi après un refus, 0 s'il n'y en a pas */

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

void wifictl_get(wifictl_status_t *out)
{
    LOCK();
    *out = st;
    UNLOCK();
    out->asking = out->modem && !out->supported && platform_millis() - ask_ms < ASK_MS;
}

int wifictl_found_list(wifictl_ap_t *out, int max)
{
    LOCK();
    int n = n_found < max ? n_found : max;
    memcpy(out, found, sizeof(wifictl_ap_t) * (size_t)n);
    UNLOCK();
    return n;
}

void wifictl_refresh(void)
{
    ask_ms = platform_millis();
    btlink_send("WSTAT");
}

void wifictl_scan(void)
{
    LOCK();
    n_found = 0;
    st.found = 0;
    st.scanning = true;
    st.scan_failed = false;
    st.seq++;
    UNLOCK();
    scan_ms = platform_millis();
    if (!btlink_send("WSCAN")) {
        LOCK();
        st.scanning = false;
        st.scan_failed = true;
        st.seq++;
        UNLOCK();
    }
}

static void job_set(wifictl_job_t job, const char *error)
{
    LOCK();
    st.job = job;
    st.job_error = error;
    st.seq++;
    UNLOCK();
    job_ms = platform_millis();
    if (job != WIFICTL_JOB_SENDING) {
        /* l'envoi est fini : plus de renvoi en attente, et le mot de passe ne reste pas ici */
        send_due = false;
        resend_ms = 0;
        memset(want_pass, 0, sizeof want_pass);
    }
}

void wifictl_join(const char *ssid, const char *pass)
{
    LOCK();
    snprintf(want_ssid, sizeof want_ssid, "%s", ssid);
    snprintf(want_pass, sizeof want_pass, "%s", pass ? pass : "");
    tries = 0;
    send_due = true;             /* l'envoi part de la tâche de liaison, d'un seul tenant */
    UNLOCK();
    job_set(WIFICTL_JOB_SENDING, NULL);
}

void wifictl_test(void)
{
    job_set(WIFICTL_JOB_JOINING, NULL);
    if (!btlink_send("WJOIN"))
        job_set(WIFICTL_JOB_FAILED, "Le module Wi-Fi est occupé, réessayez.");
}

void wifictl_forget(void)
{
    btlink_send("WSET -");
}

void wifictl_web(void)
{
    if (st.modem && st.web_supported)
        btlink_send("WEB ON");
}

void wifictl_job_clear(void)
{
    LOCK();
    if (st.job == WIFICTL_JOB_OK || st.job == WIFICTL_JOB_FAILED) {
        st.job = WIFICTL_JOB_NONE;
        st.seq++;
    }
    UNLOCK();
}

/* Nom, mot de passe par morceaux, puis de quoi vérifier que tout est arrivé */
static bool send_config(void)
{
    char m[BL_MSG_MAX];
    uint8_t all[WIFICTL_SSID_MAX + WIFICTL_PASS_MAX];
    size_t n = strlen(want_ssid), p = strlen(want_pass);
    memcpy(all, want_ssid, n);
    memcpy(all + n, want_pass, p);
    snprintf(m, sizeof m, "WSET S %s", want_ssid);
    bool ok = btlink_send(m);
    for (size_t off = 0; ok && off < p; off += PART_MAX) {
        snprintf(m, sizeof m, "WSET P %.*s", PART_MAX, want_pass + off);
        ok = btlink_send(m);
    }
    snprintf(m, sizeof m, "WSET GO %u %u %04x", (unsigned)n, (unsigned)p, bl_crc16(all, n + p));
    ok = ok && btlink_send(m);
    memset(m, 0, sizeof m);
    return ok;
}

static void on_found(const char *args)
{
    /* « <dBm> <0|1> <nom> » : une seule espace avant le nom, qui peut lui-même commencer par une espace */
    int rssi = 0, secure = 0, used = 0;
    if (sscanf(args, "%d %d%n", &rssi, &secure, &used) < 2 || !used || args[used] != ' ' || !args[used + 1])
        return;
    const char *name = args + used + 1;
    int i;
    for (i = 0; i < n_found; i++)
        if (!strcmp(found[i].ssid, name))
            break;
    if (i == n_found) {
        if (n_found == WIFICTL_FOUND_MAX)
            return;
        n_found++;
        snprintf(found[i].ssid, sizeof found[i].ssid, "%s", name);
    }
    found[i].rssi = (int8_t)(rssi < -127 ? -127 : rssi > 0 ? 0 : rssi);
    found[i].secure = secure != 0;
    st.found = (uint8_t)n_found;
}

static const char *join_error(const char *cause)
{
    if (!strcmp(cause, "PASS"))
        return "Mot de passe refusé par le réseau.";
    if (!strcmp(cause, "ABSENT"))
        return "Réseau introuvable : trop loin, ou éteint.";
    if (!strcmp(cause, "AUCUN"))
        return "Aucun réseau n'est enregistré.";
    return "Le réseau a refusé la connexion.";
}

static bool is_ip(const char *s)
{
    return s[0] >= '0' && s[0] <= '9';
}

void wifictl_event(const char *m)
{
    wifictl_job_t job = WIFICTL_JOB_NONE;
    const char *error = NULL;
    bool refused = false;
    LOCK();
    if (!strncmp(m, "WCFG ", 5)) {
        st.supported = true;
        snprintf(st.ssid, sizeof st.ssid, "%s", m[5] == '1' && m[6] == ' ' ? m + 7 : "");
        if (!st.ssid[0]) {
            st.net = WIFICTL_NET_OFF;
            st.ip[0] = 0;
        }
    } else if (!strncmp(m, "WKEY ", 5)) {
        st.rf_key = m[5] == '1';
    } else if (!strncmp(m, "WEB ", 4)) {
        st.web_supported = true;
        st.web_on = m[4] == '1';
    } else if (!strncmp(m, "NET STA ", 8) || !strncmp(m, "UPDATE STA ", 11)) {
        const char *a = m + (m[0] == 'N' ? 8 : 11);
        st.net = is_ip(a) ? WIFICTL_NET_ON : WIFICTL_NET_FAILED;
        snprintf(st.ip, sizeof st.ip, "%s", is_ip(a) ? a : "");
    } else if (!strcmp(m, "NET OFF")) {
        st.net = WIFICTL_NET_OFF;
        st.ip[0] = 0;
    } else if (!strncmp(m, "WFOUND ", 7)) {
        on_found(m + 7);
    } else if (!strncmp(m, "WSCAN END", 9)) {
        st.scanning = false;
    } else if (!strcmp(m, "WSCAN ERR")) {
        st.scanning = false;
        st.scan_failed = true;
    } else if (!strcmp(m, "WSET OK")) {
        if (st.job == WIFICTL_JOB_SENDING)
            job = WIFICTL_JOB_JOINING;
    } else if (!strncmp(m, "WSET ERR", 8)) {
        if (st.job == WIFICTL_JOB_SENDING) {
            /* Un message s'est perdu en route : l'envoi sera refait. Pas tout de suite : la suite du
             * premier envoi arrive encore au modem, qui la refuse aussi. */
            if (!strcmp(m + 8, " MEMOIRE")) {
                job = WIFICTL_JOB_FAILED;
                error = "Le module n'a pas pu enregistrer le réseau.";
            } else {
                refused = true;
            }
        }
    } else if (!strncmp(m, "WJOIN OK", 8)) {
        if (st.job == WIFICTL_JOB_JOINING || st.job == WIFICTL_JOB_SENDING)
            job = WIFICTL_JOB_OK;
        st.net = WIFICTL_NET_ON;
        snprintf(st.ip, sizeof st.ip, "%s", m[8] == ' ' ? m + 9 : "");
    } else if (!strncmp(m, "WJOIN FAIL", 10)) {
        if (st.job == WIFICTL_JOB_JOINING || st.job == WIFICTL_JOB_SENDING) {
            job = WIFICTL_JOB_FAILED;
            error = join_error(m[10] == ' ' ? m + 11 : "");
        }
        st.net = WIFICTL_NET_FAILED;
        st.ip[0] = 0;
    } else if (!strncmp(m, "HELLO", 5)) {
        /* le modem vient de démarrer : son Wi-Fi est éteint, ou il l'annoncera */
        st.net = WIFICTL_NET_OFF;
        st.ip[0] = 0;
        st.web_on = false;
    } else {
        UNLOCK();
        return;
    }
    st.seq++;
    UNLOCK();
    if (refused)
        resend_ms = (platform_millis() + RESEND_MS) | 1u;
    if (job != WIFICTL_JOB_NONE)
        job_set(job, error);
}

void wifictl_link(bool up)
{
    LOCK();
    st.modem = up;
    st.supported = false;        /* jusqu'à sa réponse : le modem a pu changer de version */
    st.web_supported = st.web_on = false;
    st.scanning = false;
    st.net = WIFICTL_NET_OFF;
    st.ip[0] = 0;
    st.seq++;
    bool busy = st.job == WIFICTL_JOB_SENDING || st.job == WIFICTL_JOB_JOINING;
    UNLOCK();
    if (!up && busy)
        job_set(WIFICTL_JOB_FAILED, "Liaison avec le module perdue.");
    if (up)
        wifictl_refresh();
}

void wifictl_poll(void)
{
    uint32_t now = platform_millis();
    if (resend_ms && (int32_t)(now - resend_ms) >= 0) {
        resend_ms = 0;
        if (st.job == WIFICTL_JOB_SENDING) {
            if (tries < SEND_TRIES)
                send_due = true;
            else
                job_set(WIFICTL_JOB_FAILED, "Le module n'a pas pu enregistrer le réseau.");
        }
    }
    /* Seulement tant que l'envoi est en cours : une réponse arrivée entre-temps a effacé le mot de
     * passe, et un renvoi partirait avec un mot de passe vide, que le modem enregistrerait. */
    if (send_due && st.job != WIFICTL_JOB_SENDING)
        send_due = false;
    if (send_due) {
        send_due = false;
        resend_ms = 0;
        tries++;
        job_ms = now;
        send_config();           /* file pleine ou message perdu : le délai ci-dessous fera recommencer */
    }
    if (st.job == WIFICTL_JOB_SENDING && now - job_ms > SEND_MS) {
        if (tries < SEND_TRIES)
            send_due = true;
        else
            job_set(WIFICTL_JOB_FAILED, "Le module Wi-Fi ne répond pas.");
    } else if (st.job == WIFICTL_JOB_JOINING && now - job_ms > JOIN_MS) {
        job_set(WIFICTL_JOB_FAILED, "Le module Wi-Fi ne répond pas.");
    }
    if (st.scanning && now - scan_ms > SCAN_MS) {
        LOCK();
        st.scanning = false;
        st.scan_failed = n_found == 0;
        st.seq++;
        UNLOCK();
    }
}
