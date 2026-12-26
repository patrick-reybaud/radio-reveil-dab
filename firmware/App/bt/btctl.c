#include "btctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "btaudio.h"
#include "audio_out.h"
#include "btlink.h"
#include "btspk.h"
#include "log.h"
#include "settings.h"
#include "task.h"

/* État écrit par la tâche de liaison (événements du modem), lu par la tâche UI : copié sous
 * section critique, il est petit. */
static btctl_status_t st;
static btctl_device_t found[BTCTL_FOUND_MAX];
static int n_found;
static bool muted;
static duo_mode_t duo_mode;       /* ce qui est appliqué à la sortie audio (btctl_tick) */
static uint16_t duo_ms;

#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

void btctl_get(btctl_status_t *out)
{
    LOCK();
    *out = st;
    UNLOCK();
    /* le son qui arrive fait foi, même si l'événement de lecture s'est perdu */
    if (out->phone && btaudio_active())
        out->phone_playing = true;
}

int btctl_found_list(btctl_device_t *out, int max)
{
    LOCK();
    int n = n_found < max ? n_found : max;
    memcpy(out, found, sizeof(btctl_device_t) * (size_t)n);
    UNLOCK();
    /* Dans l'ordre de leur découverte : une liste qui se retrie pendant qu'on vise une ligne fait
     * choisir la voisine. Le niveau reçu est affiché sur chaque ligne. */
    return n;
}

void btctl_scan(bool on)
{
    if (on) {
        LOCK();
        n_found = 0;
        st.found = 0;
        st.scanning = true;
        st.seq++;
        UNLOCK();
    }
    btlink_send(on ? "SCAN ON" : "SCAN OFF");
}

void btctl_speaker_connect(const char *addr, const char *name)
{
    char m[48];
    /* le message est limité à 47 octets : le nom est tronqué au besoin */
    snprintf(m, sizeof m, "SPK CONNECT %s %s", addr, name ? name : "");
    LOCK();
    st.speaker = BTCTL_SPK_CONNECTING;
    snprintf(st.speaker_name, sizeof st.speaker_name, "%s", name && name[0] ? name : addr);
    snprintf(st.speaker_addr, sizeof st.speaker_addr, "%s", addr);
    st.fail_shown = false;      /* nouvelle demande : l'échec d'avant n'a plus à s'afficher */
    st.scanning = false;
    st.seq++;
    UNLOCK();
    btlink_send("SCAN OFF");
    btlink_send(m);
}

void btctl_speaker_disconnect(void)
{
    LOCK();
    st.fail_shown = false;      /* l'enceinte est oubliée : son échec aussi */
    st.seq++;
    UNLOCK();
    btlink_send("SPK OFF");
}

void btctl_speaker_retry(void)
{
    char m[48], addr[18];
    LOCK();
    memcpy(addr, st.speaker_addr, sizeof addr);
    if (addr[0]) {
        /* le module garde le nom entier de l'enceinte qu'il connaît déjà : celui-ci peut être coupé */
        snprintf(m, sizeof m, "SPK CONNECT %s %s", addr, st.speaker_name);
        st.speaker = BTCTL_SPK_CONNECTING;
        st.fail_shown = false;
        st.seq++;
    }
    UNLOCK();
    if (addr[0])
        btlink_send(m);
}

void btctl_phone_disconnect(void)
{
    btlink_send("SINK DISCONNECT");
}

void btctl_player(const char *key)
{
    char m[24];
    snprintf(m, sizeof m, "AVRC %s", key);
    btlink_send(m);
}

/* ---------------------------------------------------------------- événements du modem */

static void set_name(char *dst, const char *src)
{
    snprintf(dst, BTCTL_NAME_MAX, "%s", src);
}

/* Adresse de l'enceinte, qui suit « SPK ON », « SPK CONNECTING » et « SPK WAIT » */
static void set_speaker_addr(const char *m)
{
    const char *sp = strrchr(m, ' ');
    if (sp && strlen(sp + 1) == 17)
        memcpy(st.speaker_addr, sp + 1, 18);
}

static void on_found(const char *args)
{
    /* « <adresse> <rssi> <nom éventuel> » */
    char addr[18];
    int rssi = 0, used = 0;
    if (sscanf(args, "%17s %d %n", addr, &rssi, &used) < 2)
        return;
    const char *name = used ? args + used : "";
    int i;
    for (i = 0; i < n_found; i++)
        if (!strcmp(found[i].addr, addr))
            break;
    if (i == n_found) {
        if (n_found == BTCTL_FOUND_MAX)
            return;
        n_found++;
        memset(&found[i], 0, sizeof found[i]);
        snprintf(found[i].addr, sizeof found[i].addr, "%s", addr);
    }
    found[i].rssi = (int8_t)rssi;
    if (name[0])
        set_name(found[i].name, name);
    st.found = (uint8_t)n_found;
}

void btctl_event(const char *m)
{
    LOCK();
    st.seq++;
    if (!strncmp(m, "HELLO", 5)) {
        st.modem = true;
    } else if (!strncmp(m, "BT ON ", 6)) {
        set_name(st.local_name, m + 6);
    } else if (!strcmp(m, "MODE OFF")) {
        /* Bluetooth du modem éteint (mode mise à jour) : ni téléphone ni enceinte reliés */
        st.phone = st.phone_playing = false;
        if (st.speaker != BTCTL_SPK_NONE)
            st.speaker = BTCTL_SPK_WAIT;
    } else if (!strcmp(m, "MODE SINK") || !strcmp(m, "SPK OFF")) {
        st.speaker = BTCTL_SPK_NONE;
        st.speaker_name[0] = 0;
        st.speaker_addr[0] = 0;
    } else if (!strncmp(m, "MODE SPK", 8)) {
        /* ancien modem : en émetteur, il ne tient plus le téléphone */
        st.speaker = BTCTL_SPK_CONNECTING;
        st.phone = st.phone_playing = false;
    } else if (!strncmp(m, "SPK CONNECTING", 14) || !strcmp(m, "SPK LOST")) {
        st.speaker = BTCTL_SPK_CONNECTING;
        set_speaker_addr(m);
    } else if (!strncmp(m, "SPK ON", 6)) {
        st.speaker = BTCTL_SPK_ON;
        st.fail_shown = false;
        set_speaker_addr(m);
    } else if (!strncmp(m, "SPK WAIT", 8)) {
        st.speaker = BTCTL_SPK_WAIT;
        set_speaker_addr(m);
    } else if (!strncmp(m, "SPK NAME ", 9)) {
        if (m[9])
            set_name(st.speaker_name, m + 9);
    } else if (!strncmp(m, "SPK FAIL", 8)) {
        /* « SPK FAIL » : injoignable ; « SPK FAIL BUSY » : elle sert déjà un autre appareil ;
         * « SPK FAIL 04 » (module 0.12.0) : la cause, en hexadécimal (btctl.h) */
        st.speaker = BTCTL_SPK_NONE;
        st.fail_busy = !strcmp(m + 8, " BUSY");
        st.fail_code = st.fail_busy ? 0x67 : (uint8_t)strtoul(m + 8, NULL, 16);
        st.fail_shown = true;
        set_name(st.fail_name, st.speaker_name);
        st.fail_seq++;
    } else if (!strncmp(m, "SINK ON", 7)) {
        st.phone = true;
        st.phone_playing = false;
        set_name(st.phone_name, "Téléphone");
    } else if (!strncmp(m, "SINK NAME ", 10)) {
        set_name(st.phone_name, m + 10);
    } else if (!strncmp(m, "PAIRED ", 7)) {
        if (!st.phone)
            set_name(st.phone_name, m + 7);
    } else if (!strcmp(m, "SINK OFF")) {
        st.phone = st.phone_playing = false;
        btaudio_phone_paused(false);
        st.title[0] = st.artist[0] = st.album[0] = 0;
    } else if (!strncmp(m, "META ", 5) && m[5] && m[6] == ' ') {
        /* « META T <titre> », « META A <artiste> », « META B <album> », « META STATE PLAY » */
        char *dst = m[5] == 'T' ? st.title : m[5] == 'A' ? st.artist : m[5] == 'B' ? st.album : NULL;
        if (dst)
            snprintf(dst, BTCTL_META_MAX, "%s", m + 7);
    } else if (!strcmp(m, "META STATE PLAY")) {
        st.phone_playing = true;
        btaudio_phone_paused(false);
    } else if (!strcmp(m, "META STATE PAUSE")) {
        st.phone_playing = false;
        btaudio_phone_paused(true);
    } else if (!strcmp(m, "SINK PLAY")) {
        st.phone_playing = true;
        btaudio_phone_paused(false);
    } else if (!strcmp(m, "SINK PAUSE")) {
        st.phone_playing = false;
        btaudio_phone_paused(true);
    } else if (!strncmp(m, "FOUND ", 6)) {
        on_found(m + 6);
    } else if (!strcmp(m, "SCAN OFF")) {
        st.scanning = false;
    } else if (!strcmp(m, "SCAN ON")) {
        st.scanning = true;
    }
    UNLOCK();
}

void btctl_link(bool up)
{
    LOCK();
    st.modem = up;
    if (!up) {
        st.phone = st.phone_playing = false;
        st.scanning = false;
        /* L'enceinte n'est plus reliée tant que le modem ne l'a pas redit : sans cela le
         * haut-parleur du poste resterait coupé au retour de la liaison */
        if (st.speaker != BTCTL_SPK_NONE)
            st.speaker = BTCTL_SPK_WAIT;
    }
    st.seq++;
    UNLOCK();
    if (up)
        btlink_send("MODE");   /* le modem redit son rôle : enceinte ou téléphone */
}

bool btctl_speaker_on(void)
{
    return st.modem && st.speaker == BTCTL_SPK_ON;
}

void btctl_tick(void)
{
    /* Enceinte en marche : le haut-parleur du poste se tait, sauf si l'on a demandé les deux
     * (Réglages › Bluetooth, duo.h), et sauf pendant un réveil (l'enceinte peut être éteinte ou hors
     * de portée : la sonnerie doit s'entendre). */
    const settings_t *s = settings_get();
    bool spk = btctl_speaker_on();
    duo_mode_t mode = spk ? (duo_mode_t)s->spk_duo : DUO_OFF;
    bool mute = spk && mode == DUO_OFF && app_mode() != APP_RINGING;
    /* Quand le poste joue avec l'enceinte, réveil compris, il est retardé pour tomber avec elle */
    uint16_t ms = spk ? duo_delay_ms(s->spk_delay) : 0;
    if (mode != duo_mode || ms != duo_ms) {
        audio_out_duo(mode, ms);
        if (mode != duo_mode && (mode != DUO_OFF || duo_mode != DUO_OFF))
            LOG("bt", "poste et enceinte : %s, poste retardé de %u ms",
                mode == DUO_BOTH ? "les deux jouent" : mode == DUO_LEFT ? "stéréo, poste à gauche"
                : mode == DUO_RIGHT ? "stéréo, poste à droite" : "le poste se tait", (unsigned)ms);
        duo_mode = mode;
        duo_ms = ms;
    }
    if (mute != muted) {
        muted = mute;
        audio_out_mute_internal(mute);
        LOG("bt", "haut-parleur du poste %s", mute ? "coupé (enceinte Bluetooth)" : "rétabli");
    }
    btspk_enable(spk);
}
