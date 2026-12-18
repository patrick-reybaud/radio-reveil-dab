/* Bluetooth simulé : même API que sur la carte (btctl.h), pour l'interface et les captures.
 *
 * SIM_BT=phone : un téléphone connecté qui joue ; SIM_BT=speaker : une enceinte reliée ;
 * SIM_BT=both : les deux à la fois.
 * La recherche fait apparaître des appareils un à un ; une connexion aboutit en 2 s.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btctl.h"

#include <SDL.h>

static btctl_status_t st;
static bool init;
static uint32_t scan_t0, spk_t0;

static const struct { const char *addr, *name; int rssi; uint32_t at_ms; } fake[] = {
    { "4c:87:5d:1a:22:31", "JBL Flip 5", -58, 900 },
    { "00:0c:8a:7e:51:09", "Bose QuietComfort 35", -66, 1700 },
    { "70:26:05:c4:12:e8", "Marshall Emberton", -72, 2600 },
    { "fc:58:fa:03:9b:44", "", -81, 3400 },
};
#define N_FAKE (int)(sizeof fake / sizeof fake[0])

static void ensure_init(void)
{
    if (init)
        return;
    init = true;
    st.modem = true;
    snprintf(st.local_name, sizeof st.local_name, "Tuner 1975");
    const char *mode = getenv("SIM_BT");
    if (mode && (!strcmp(mode, "phone") || !strcmp(mode, "both"))) {
        st.phone = st.phone_playing = true;
        snprintf(st.phone_name, sizeof st.phone_name, "Pixel 8");
        snprintf(st.title, sizeof st.title, "So What");
        snprintf(st.artist, sizeof st.artist, "Miles Davis");
        snprintf(st.album, sizeof st.album, "Kind of Blue");
    }
    if (mode && (!strcmp(mode, "speaker") || !strcmp(mode, "both"))) {
        st.speaker = BTCTL_SPK_ON;
        snprintf(st.speaker_name, sizeof st.speaker_name, "JBL Flip 5");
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
    }
    if (st.speaker == BTCTL_SPK_CONNECTING && now - spk_t0 > 2000) {
        st.speaker = BTCTL_SPK_ON;
        st.seq++;
    }
}

void btctl_get(btctl_status_t *out)
{
    advance();
    *out = st;
}

int btctl_found_list(btctl_device_t *out, int max)
{
    advance();
    int n = st.found < max ? st.found : max;
    for (int i = 0; i < n; i++) {
        snprintf(out[i].addr, sizeof out[i].addr, "%s", fake[i].addr);
        snprintf(out[i].name, sizeof out[i].name, "%s", fake[i].name);
        out[i].rssi = (int8_t)fake[i].rssi;
    }
    return n;
}

void btctl_scan(bool on)
{
    ensure_init();
    st.scanning = on;
    st.found = 0;
    scan_t0 = SDL_GetTicks();
    st.seq++;
}

void btctl_speaker_connect(const char *addr, const char *name)
{
    ensure_init();
    st.scanning = false;
    st.speaker = BTCTL_SPK_CONNECTING;   /* le modem tient téléphone et enceinte ensemble */
    snprintf(st.speaker_name, sizeof st.speaker_name, "%s", name && name[0] ? name : addr);
    spk_t0 = SDL_GetTicks();
    st.seq++;
}

void btctl_player(const char *key)
{
    ensure_init();
    if (!strcmp(key, "PAUSE"))
        st.phone_playing = false;
    else if (!strcmp(key, "PLAY"))
        st.phone_playing = st.phone;
    st.seq++;
}

void btctl_phone_disconnect(void)
{
    ensure_init();
    st.phone = st.phone_playing = false;
    st.title[0] = st.artist[0] = st.album[0] = 0;
    st.seq++;
}

void btctl_speaker_disconnect(void)
{
    ensure_init();
    st.speaker = BTCTL_SPK_NONE;
    st.speaker_name[0] = 0;
    st.seq++;
}
