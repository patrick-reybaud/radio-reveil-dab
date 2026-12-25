/* Wi-Fi simulé : même API que sur la carte (wifictl.h), pour l'interface et les captures.
 *
 * SIM_WIFI=aucun : pas de réseau réglé ; ancien : module d'avant la version 0.7.0 ; relie : Wi-Fi
 * relié ; echec : dernier essai manqué ; essai : connexion en cours.
 * La recherche fait apparaître des réseaux un à un. Une connexion aboutit en 3 s, sauf avec le mot
 * de passe « mauvais123 » (refusé) ou sur le réseau « absent ».
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wifictl.h"

#include <SDL.h>

static wifictl_status_t st;
static bool init;
static uint32_t scan_t0, job_t0;
static char join_ssid[33], join_pass[65];

static const struct { const char *ssid; int rssi; bool secure; uint32_t at_ms; } fake[] = {
    { "Livebox-7A3C", -47, true, 700 },
    { "Freebox-4D21B0", -63, true, 900 },
    { "Bbox-E6F2", -71, true, 1300 },
    { "Atelier du rez-de-chaussée", -74, true, 1500 },
    { "FreeWifi_secure", -78, true, 1900 },
    { "Invités", -82, false, 2300 },
};
#define N_FAKE (int)(sizeof fake / sizeof fake[0])

static void ensure_init(void)
{
    if (init)
        return;
    init = true;
    const char *m = getenv("SIM_WIFI");
    st.modem = true;
    st.supported = !(m && !strcmp(m, "ancien"));
    st.rf_key = true;
    st.web_supported = st.supported;
    if (!(m && !strcmp(m, "aucun")))
        snprintf(st.ssid, sizeof st.ssid, "Livebox-7A3C");
    if (m && !strcmp(m, "relie")) {
        st.net = WIFICTL_NET_ON;
        snprintf(st.ip, sizeof st.ip, "192.168.1.42");
    } else if (m && !strcmp(m, "echec")) {
        st.net = WIFICTL_NET_FAILED;
    } else if (m && !strcmp(m, "essai")) {
        st.job = WIFICTL_JOB_JOINING;
        job_t0 = SDL_GetTicks() + 3600000;
    }
}

static void advance(void)
{
    ensure_init();
    uint32_t now = SDL_GetTicks();
    if (st.scanning) {
        int n = 0;
        for (int i = 0; i < N_FAKE; i++)
            if (now - scan_t0 >= fake[i].at_ms)
                n++;
        if (n != st.found) {
            st.found = (uint8_t)n;
            st.seq++;
        }
        if (now - scan_t0 > 2800) {
            st.scanning = false;
            st.seq++;
        }
    }
    if (st.job == WIFICTL_JOB_SENDING && (int32_t)(now - job_t0) > 400) {
        st.job = WIFICTL_JOB_JOINING;
        snprintf(st.ssid, sizeof st.ssid, "%s", join_ssid);
        st.seq++;
    } else if (st.job == WIFICTL_JOB_JOINING && (int32_t)(now - job_t0) > 3000) {
        if (!strcmp(join_pass, "mauvais123")) {
            st.job = WIFICTL_JOB_FAILED;
            st.job_error = "Mot de passe refusé par le réseau.";
            st.net = WIFICTL_NET_FAILED;
            st.ip[0] = 0;
        } else if (!strcmp(st.ssid, "absent")) {
            st.job = WIFICTL_JOB_FAILED;
            st.job_error = "Réseau introuvable : trop loin, ou éteint.";
            st.net = WIFICTL_NET_FAILED;
            st.ip[0] = 0;
        } else {
            st.job = WIFICTL_JOB_OK;
            st.net = WIFICTL_NET_ON;
            snprintf(st.ip, sizeof st.ip, "192.168.1.42");
        }
        st.seq++;
    }
}

void wifictl_get(wifictl_status_t *out)
{
    advance();
    *out = st;
}

int wifictl_found_list(wifictl_ap_t *out, int max)
{
    advance();
    int n = st.found < max ? st.found : max;
    for (int i = 0; i < n; i++) {
        snprintf(out[i].ssid, sizeof out[i].ssid, "%s", fake[i].ssid);
        out[i].rssi = (int8_t)fake[i].rssi;
        out[i].secure = fake[i].secure;
    }
    return n;
}

void wifictl_refresh(void)
{
    ensure_init();
}

/* Page de configuration : le Wi-Fi s'allume pour elle, s'il y a un réseau */
void wifictl_web(void)
{
    ensure_init();
    if (!st.web_supported || !st.ssid[0])
        return;
    st.web_on = true;
    if (st.net == WIFICTL_NET_OFF) {
        st.net = WIFICTL_NET_ON;
        snprintf(st.ip, sizeof st.ip, "192.168.1.42");
    }
    st.seq++;
}

void wifictl_scan(void)
{
    ensure_init();
    st.scanning = true;
    st.scan_failed = false;
    st.found = 0;
    /* captures d'écran : la liste est là tout de suite */
    scan_t0 = SDL_GetTicks() - (getenv("SIM_WIFI_VITE") ? 5000u : 0u);
    st.seq++;
}

void wifictl_join(const char *ssid, const char *pass)
{
    ensure_init();
    snprintf(join_ssid, sizeof join_ssid, "%s", ssid);
    snprintf(join_pass, sizeof join_pass, "%s", pass ? pass : "");
    st.job = WIFICTL_JOB_SENDING;
    st.job_error = NULL;
    job_t0 = SDL_GetTicks();
    st.seq++;
}

void wifictl_test(void)
{
    ensure_init();
    join_pass[0] = 0;
    st.job = WIFICTL_JOB_JOINING;
    st.job_error = NULL;
    job_t0 = SDL_GetTicks();
    st.seq++;
}

void wifictl_forget(void)
{
    ensure_init();
    st.ssid[0] = st.ip[0] = 0;
    st.net = WIFICTL_NET_OFF;
    st.seq++;
}

void wifictl_job_clear(void)
{
    if (st.job == WIFICTL_JOB_OK || st.job == WIFICTL_JOB_FAILED)
        st.job = WIFICTL_JOB_NONE;
}
