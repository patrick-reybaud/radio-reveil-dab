/* Bluetooth simulé : même API que sur la carte (btctl.h), pour l'interface et les captures.
 *
 * SIM_BT=phone : un téléphone connecté qui joue ; SIM_BT=speaker : une enceinte reliée ;
 * SIM_BT=both : les deux à la fois ; SIM_BT=echec : une enceinte gardée qu'on n'a pas pu joindre
 * (SIM_BT_CAUSE : la cause en hexadécimal, 04 par défaut, voir btctl.h).
 * La recherche fait apparaître des appareils un à un ; une connexion aboutit en 2 s.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_out.h"
#include "btctl.h"
#include "duoctl.h"
#include "sim.h"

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
        snprintf(st.speaker_addr, sizeof st.speaker_addr, "%s", fake[0].addr);
    }
    if (mode && !strcmp(mode, "echec")) {
        const char *cause = getenv("SIM_BT_CAUSE");
        st.phone = st.phone_playing = true;
        snprintf(st.phone_name, sizeof st.phone_name, "Pixel 8");
        st.speaker = BTCTL_SPK_WAIT;
        snprintf(st.speaker_name, sizeof st.speaker_name, "JBL Flip 5");
        snprintf(st.speaker_addr, sizeof st.speaker_addr, "%s", fake[0].addr);
        snprintf(st.fail_name, sizeof st.fail_name, "JBL Flip 5");
        st.fail_code = (uint8_t)strtoul(cause ? cause : "04", NULL, 16);
        st.fail_shown = true;
        st.fail_seq = 1;
    }
}

static uint32_t mic_t0, mic_dur;
static unsigned mic_bip;       /* durée du bip annoncée par la radio */
static int mic_step;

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
    /* le module, pour la mesure par ses micros : « prêt » 550 ms après la demande (il réveille son codec),
     * puis sa mesure à la fin de l'écoute (une enceinte à 337 ms, à une milliseconde près d'une fois à l'autre) */
    if (mic_step == 1 && now - mic_t0 >= 550) {
        char m[24];
        mic_step = 2;
        snprintf(m, sizeof m, "MIC PRET %u", mic_bip);
        duoctl_event(m);
    } else if (mic_step == 2 && now - mic_t0 >= 550 + mic_dur) {
        char m[48];
        mic_step = 0;
        snprintf(m, sizeof m, "MIC OK %u -295 -420 810 720 -700 0", 3365u + (now & 7u));
        duoctl_event(m);
    }
    /* comme btctl_tick() sur la carte : le profil de l'enceinte, et ce qui joue (duoctl.c) */
    duoctl_tick(st.speaker == BTCTL_SPK_ON, st.speaker_addr, false, true);
}

void bt_sim_mic(const char *cmd)
{
    unsigned dur, min, max, bip;
    if (sscanf(cmd, "MIC ECOUTE %u %u %u %u", &dur, &min, &max, &bip) == 4) {
        mic_step = 1;
        mic_dur = dur;
        mic_bip = bip;
        mic_t0 = SDL_GetTicks();
    }
}

/* Sortie audio : le simulateur n'en a pas pour cela ; les bips « jouent » le temps qu'ils dureraient */
static uint32_t bips_t0, bips_n;
void audio_out_mute_internal(bool mute) { (void)mute; }
void audio_out_duo(duo_mode_t mode, uint16_t delay_ms) { (void)mode, (void)delay_ms; }
void audio_out_duo_volumes(uint8_t local_tenths, uint8_t remote_tenths, bool ringing) { (void)local_tenths, (void)remote_tenths, (void)ringing; }
void audio_out_bips_level(int16_t local_tenths, int16_t remote_tenths) { (void)local_tenths, (void)remote_tenths; }
bool audio_out_bips(uint8_t cycles, int16_t local_tenths, int16_t remote_tenths, bool ear)
{
    (void)local_tenths, (void)remote_tenths, (void)ear;
    bips_t0 = SDL_GetTicks();
    bips_n = cycles;
    return true;
}
/* silence et bip éclair : rien à jouer ici, la mesure vient du faux module (bt_sim_mic) */
static bool sim_muted;
bool audio_out_flash_mute(bool on) { sim_muted = on; return true; }
bool audio_out_flash_muted(void) { return sim_muted; }
void audio_out_tap_hold(bool on) { (void)on; }
void audio_out_hold_loud(bool loud) { (void)loud; }
bool audio_out_flash_fire(int16_t local_tenths, int16_t remote_tenths)
{
    (void)local_tenths, (void)remote_tenths;
    return true;
}
int16_t audio_out_tap_level(void) { return -150; }
int16_t audio_out_local_level(void) { return -150; }
uint32_t audio_out_rate(void) { return 48000; }
void audio_out_amp_need(uint32_t ms) { (void)ms; }
bool audio_out_amp_ready(void) { return true; }

uint8_t audio_out_bips_left(void)
{
    uint32_t done = (SDL_GetTicks() - bips_t0) / 4000u;
    return (uint8_t)(done >= bips_n ? 0 : bips_n - done);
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
    st.fail_shown = false;
    st.speaker = BTCTL_SPK_CONNECTING;   /* le modem tient téléphone et enceinte ensemble */
    snprintf(st.speaker_name, sizeof st.speaker_name, "%s", name && name[0] ? name : addr);
    snprintf(st.speaker_addr, sizeof st.speaker_addr, "%s", addr);
    spk_t0 = SDL_GetTicks();
    st.seq++;
}

void btctl_speaker_retry(void)
{
    ensure_init();
    if (!st.speaker_addr[0])
        return;
    st.fail_shown = false;
    st.speaker = BTCTL_SPK_CONNECTING;   /* ici elle revient toujours, en 2 s */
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
    st.speaker_addr[0] = 0;
    st.fail_shown = false;
    st.seq++;
}
