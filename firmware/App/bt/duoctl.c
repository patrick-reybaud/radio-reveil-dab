#include "duoctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "btlink.h"
#include "duo.h"
#include "log.h"
#include "platform.h"
#include "settings.h"
#include "spkprof.h"
#include "task.h"

#define SAVE_MS 2000u           /* les profils s'écrivent deux secondes après le dernier changement */

/* État écrit par la tâche de liaison (enceinte, messages du module) et par l'interface (réglages à
 * l'écran) : sous section critique, il est petit. */
#define LOCK() taskENTER_CRITICAL()
#define UNLOCK() taskEXIT_CRITICAL()

static struct {
    bool spk, ringing, awake;
    bool has_addr;
    uint8_t addr[6];
    /* réglages en cours : ceux du profil de l'enceinte, ou ceux d'origine */
    uint16_t delay_ms;
    uint8_t vol_local, vol_remote;
    bool measured;
    uint8_t bips;
    bool ear;                   /* bips d'essai à l'oreille, et non de mesure */
    int16_t lvl_local, lvl_remote;      /* niveaux des bips en cours */
    uint32_t seq;
    uint32_t changed_ms;        /* dernier changement d'un profil */
    /* module */
    bool peer;                  /* il a parlé SYNC depuis que la liaison est là */
    char etat[56];              /* dernier « SYNC ETAT » parti */
    /* ce qui est appliqué à la sortie audio */
    int8_t out_mode;
    uint16_t out_delay;
    uint8_t out_local, out_remote;
    bool out_ringing;
    bool out_muted;
} d = {.out_mode = -1};

/* Appelée une fois, avant les tâches qui se servent de ce fichier : lire les profils prend le verrou du
 * stockage, ce qui ne doit jamais se faire sous section critique */
void duoctl_init(void)
{
    spkprof_init();
    d.delay_ms = duo_delay_ms(settings_get()->spk_delay);
}

/* Réglages de l'enceinte dont l'adresse vient d'être apprise, ou ceux d'origine. Sous verrou. */
static void load(bool use)
{
    const spkprof_t *p = d.has_addr ? spkprof_find(d.addr, use) : NULL;
    d.delay_ms = duo_delay_ms(p ? p->delay : settings_get()->spk_delay);
    d.vol_local = p ? p->vol_local : d.has_addr ? DUOCTL_LOCAL_DEFAULT : 0;
    d.vol_remote = p ? p->vol_remote : 0;
    d.measured = p && p->measured;
    if (spkprof_dirty())
        d.changed_ms = platform_millis();
    d.seq++;
}

/* Garde les réglages en cours dans le profil de l'enceinte connue. Sous verrou. */
static void keep(bool measured)
{
    d.measured = measured;
    if (d.has_addr) {
        spkprof_put(d.addr, duo_delay_store(d.delay_ms), d.vol_local, d.vol_remote, measured);
        d.changed_ms = platform_millis();
    }
    d.seq++;
}

void duoctl_get(duoctl_status_t *out)
{
    LOCK();
    out->speaker = d.spk;
    out->awake = d.awake;
    out->profile = d.has_addr;
    out->mode = settings_get()->spk_duo < DUO_MODES ? settings_get()->spk_duo : DUO_OFF;
    out->delay_ms = d.delay_ms;
    out->vol_local = d.vol_local;
    out->vol_remote = d.vol_remote;
    out->measured = d.measured;
    out->bips = d.bips;
    out->ear = d.bips && d.ear;
    out->seq = d.seq;
    UNLOCK();
}

void duoctl_set_mode(uint8_t mode)
{
    if (mode >= DUO_MODES)
        return;
    LOCK();
    settings_get()->spk_duo = mode;
    d.seq++;
    UNLOCK();
    settings_save();
}

void duoctl_set_delay(uint16_t ms)
{
    bool general;
    LOCK();
    d.delay_ms = duo_delay_ms(duo_delay_store(ms));     /* par pas de 5 ms, borné */
    general = !d.has_addr;
    if (general)
        settings_get()->spk_delay = duo_delay_store(ms);
    keep(false);
    UNLOCK();
    if (general)
        settings_save();
}

void duoctl_set_volumes(uint8_t local, uint8_t remote)
{
    LOCK();
    if (d.has_addr) {
        d.vol_local = local > SPKPROF_VOL_MAX ? SPKPROF_VOL_MAX : local;
        d.vol_remote = remote > SPKPROF_VOL_MAX ? SPKPROF_VOL_MAX : remote;
        keep(false);
    }
    UNLOCK();
}

void duoctl_poll(void)
{
    uint8_t blob[SPKPROF_BLOB_MAX];
    size_t n = 0;
    LOCK();
    if (spkprof_dirty() && platform_millis() - d.changed_ms >= SAVE_MS)
        n = spkprof_blob(blob, sizeof blob);
    UNLOCK();
    if (n)
        spkprof_write(blob, n);     /* hors du verrou : écrire en flash prend du temps */
}

void duoctl_link(bool up)
{
    LOCK();
    d.peer = false;
    d.etat[0] = 0;
    UNLOCK();
    if (!up)
        audio_out_bips(0, 0, 0, false);
}

/* Plus haut niveau permis de chaque côté, en dixièmes de dB : celui que donne le volume maximal réglé, au
 * haut-parleur du poste et à une enceinte qui joue seule (audio_out.c) */
static int cap_local(void)
{
    uint8_t m = settings_get()->volume_max;
    return m < 100 ? -5 * (100 - m) : 0;
}

static int cap_remote(void)
{
    return cap_local() / 2;
}

/* Niveaux des bips d'essai : l'écart réglé entre les deux, le plus fort possible sans que le poste dépasse
 * DUOCTL_EAR_LEVEL ni aucun des deux son plus haut niveau. Sous verrou. */
static void ear_levels(int16_t *local, int16_t *remote)
{
    int diff = (int)d.vol_local - (int)d.vol_remote, r = DUOCTL_EAR_LEVEL + diff, cap = cap_remote();
    if (r > cap)
        r = cap;
    if (r - diff > cap_local())
        r = cap_local() + diff;
    *local = (int16_t)(r - diff);
    *remote = (int16_t)r;
}

/* Lance les bips ; rend NULL, ou pourquoi ils sont refusés (le mot de « SYNC ERR »). Hors verrou. */
static const char *start(uint8_t cycles, int local, int remote, bool ear)
{
    int16_t l = (int16_t)(local > cap_local() ? cap_local() : local), r = (int16_t)(remote > cap_remote() ? cap_remote() : remote);
    LOCK();
    const char *no = !d.spk ? "ENCEINTE" : d.ringing ? "REVEIL" : !d.awake ? "VEILLE" /* ampli coupé : le poste ne s'entendrait pas */ : NULL;
    if (ear)
        ear_levels(&l, &r);
    UNLOCK();
    if (no)
        return no;
    if (!audio_out_bips(cycles, l, r, ear))
        return "SON";           /* la sortie audio n'est pas à 48 kHz : les bips n'auraient pas leur durée */
    LOCK();
    d.ear = ear;
    d.lvl_local = l;
    d.lvl_remote = r;
    d.seq++;
    UNLOCK();
    LOG("bt", "bips %s : %u cycle(s), poste %d, enceinte %d dixièmes de dB (volume d'écoute %u)",
        ear ? "d'essai" : "de mesure", (unsigned)cycles, l, r, (unsigned)settings_get()->volume);
    return NULL;
}

bool duoctl_ear(bool on)
{
    if (on)
        return !start(DUOCTL_BIPS_MAX, 0, 0, true);
    audio_out_bips(0, 0, 0, false);
    return true;
}

/* Quatre nombres au plus, séparés par des espaces, sans rien d'autre. Rend leur nombre, -1 si illisible. */
static int numbers(const char *s, long v[4])
{
    int n = 0;
    while (*s) {
        char *end;
        if (n == 4)
            return -1;
        v[n++] = strtol(s, &end, 10);
        if (end == s || (*end && *end != ' '))
            return -1;
        s = *end ? end + 1 : end;
    }
    return n;
}

bool duoctl_event(const char *m)
{
    if (strncmp(m, "SYNC", 4) || (m[4] && m[4] != ' '))
        return false;
    const char *a = m[4] ? m + 5 : "", *err = NULL;
    long v[4];
    LOCK();
    d.peer = true;
    d.etat[0] = 0;              /* la réponse part au prochain tour, quoi qu'il arrive */
    bool has_addr = d.has_addr;
    UNLOCK();
    if (!strcmp(a, "?")) {
        ;
    } else if (!strncmp(a, "BIPS ", 5) || !strncmp(a, "ESSAI ", 6)) {
        bool ear = a[0] == 'E';
        int n = numbers(a + (ear ? 6 : 5), v);
        if (n == 1)
            v[1] = v[2] = DUOCTL_BIPS_LEVEL;
        if ((n != 1 && (n != 3 || ear)) || v[0] < 0 || v[0] > DUOCTL_BIPS_MAX || v[1] > 0 || v[1] < -900 || v[2] > 0 || v[2] < -900)
            err = "ARG";
        else if (v[0])
            err = start((uint8_t)v[0], (int)v[1], (int)v[2], ear);
        else
            audio_out_bips(0, 0, 0, false);
    } else if (!strncmp(a, "REGLE ", 6)) {
        if (numbers(a + 6, v) != 4 || v[0] < 0 || v[0] > (long)DUO_DELAY_MAX_MS || v[1] > 0 || v[1] < -SPKPROF_VOL_MAX ||
            v[2] > 0 || v[2] < -SPKPROF_VOL_MAX || v[3] < 0 || v[3] > 1)
            err = "ARG";
        else if (!has_addr)
            err = "ENCEINTE";
        else {
            LOCK();
            d.delay_ms = duo_delay_ms(duo_delay_store((uint16_t)v[0]));
            d.vol_local = (uint8_t)-v[1];
            d.vol_remote = (uint8_t)-v[2];
            keep(v[3] != 0);
            UNLOCK();
            LOG("bt", "poste et enceinte, %s : poste retardé de %ld ms, volumes en dixièmes de dB : poste %ld, enceinte %ld",
                v[3] ? "mesuré au micro" : "réglé depuis la page", v[0], v[1], v[2]);
        }
    } else if (!strncmp(a, "MODE ", 5)) {
        if (numbers(a + 5, v) != 1 || v[0] < 0 || v[0] >= DUO_MODES)
            err = "ARG";
        else
            duoctl_set_mode((uint8_t)v[0]);
    } else {
        err = "ARG";
    }
    if (err) {
        char r[24];
        snprintf(r, sizeof r, "SYNC ERR %s", err);
        btlink_send(r);
    }
    return true;
}

void duoctl_tick(bool speaker_on, const char *addr, bool ringing, bool awake)
{
    uint8_t a[6];
    bool has = spkprof_addr(addr, a);
    uint8_t left = audio_out_bips_left();
    /* les bips n'ont de sens qu'avec une enceinte et un poste en marche, et un réveil ou un minuteur passe avant */
    if (left && (!speaker_on || ringing || !awake)) {
        audio_out_bips(0, 0, 0, false);
        left = 0;
    }
    LOCK();
    bool was_on = d.spk;
    if (has != d.has_addr || (has && memcmp(a, d.addr, 6))) {
        d.has_addr = has;
        if (has)
            memcpy(d.addr, a, 6);
        load(speaker_on);
    } else if (speaker_on && !was_on) {
        load(true);             /* elle sert : la plus récente des enceintes connues */
    }
    if (speaker_on != d.spk || ringing != d.ringing || awake != d.awake || left != d.bips)
        d.seq++;
    d.spk = speaker_on;
    d.ringing = ringing;
    d.awake = awake;
    d.bips = left;
    uint8_t set = settings_get()->spk_duo;
    duo_mode_t mode = speaker_on && set < DUO_MODES ? (duo_mode_t)set : DUO_OFF;
    uint16_t delay = speaker_on ? d.delay_ms : 0;
    /* Équilibre des deux : l'enceinte en dessous du poste dès qu'elle joue ; le poste en dessous d'elle quand
     * il joue avec elle (pendant un réveil il garde son volume entier : il doit s'entendre) */
    uint8_t vol_remote = speaker_on ? d.vol_remote : 0;
    uint8_t vol_local = speaker_on && mode != DUO_OFF ? d.vol_local : 0;
    /* Essai à l'oreille : l'équilibre retouché pendant qu'il joue s'entend aussitôt */
    int16_t l = d.lvl_local, r = d.lvl_remote;
    if (left && d.ear)
        ear_levels(&l, &r);
    bool level = l != d.lvl_local || r != d.lvl_remote;
    d.lvl_local = l;
    d.lvl_remote = r;
    /* Enceinte en marche : le haut-parleur du poste se tait, sauf si l'on a demandé les deux (duo.h),
     * sauf pendant un réveil (l'enceinte peut être éteinte ou hors de portée : la sonnerie doit
     * s'entendre), et sauf pendant les bips de mesure, que le poste joue toujours */
    bool mute = speaker_on && mode == DUO_OFF && !ringing && !left;
    bool peer = d.peer;
    char etat[sizeof d.etat];
    snprintf(etat, sizeof etat, "SYNC ETAT %d %d %u %d %d %d %d %d", !speaker_on ? 0 : left ? 2 : 1, set < DUO_MODES ? set : 0,
             (unsigned)d.delay_ms, -(int)d.vol_local, -(int)d.vol_remote, d.measured ? 1 : 0, left ? l : 0, left ? r : 0);
    bool tell = peer && strcmp(etat, d.etat);
    UNLOCK();

    if ((int8_t)mode != d.out_mode || delay != d.out_delay) {
        audio_out_duo(mode, delay);
        if ((int8_t)mode != d.out_mode && (mode != DUO_OFF || d.out_mode > 0))
            LOG("bt", "poste et enceinte : %s, poste retardé de %u ms",
                mode == DUO_BOTH ? "les deux jouent" : mode == DUO_LEFT ? "stéréo, poste à gauche"
                : mode == DUO_RIGHT ? "stéréo, poste à droite" : "le poste se tait", (unsigned)delay);
        d.out_mode = (int8_t)mode;
        d.out_delay = delay;
    }
    if (vol_local != d.out_local || vol_remote != d.out_remote || ringing != d.out_ringing) {
        audio_out_duo_volumes(vol_local, vol_remote, ringing);
        d.out_local = vol_local;
        d.out_remote = vol_remote;
        d.out_ringing = ringing;
    }
    if (level)
        audio_out_bips_level(l, r);
    if (mute != d.out_muted) {
        d.out_muted = mute;
        audio_out_mute_internal(mute);
        LOG("bt", "haut-parleur du poste %s", mute ? "coupé (enceinte Bluetooth)" : "rétabli");
    }
    /* la file de la liaison peut être pleine : l'état repartira au tour suivant */
    if (tell && btlink_send(etat)) {
        LOCK();
        memcpy(d.etat, etat, sizeof d.etat);
        UNLOCK();
    }
}
