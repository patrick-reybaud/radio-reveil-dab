/* Moteur radio de la carte : implémente radio.h.
 *
 *  tâche radio : USB/C100, FIC (services, heure), MSC → superframes → AU → tampon différé ; scan
 *  tâche audio : tampon différé → FAAD2 → PCM → SAI ; PAD (DLS, DL+, diaporama) au moment de
 *                l'écoute, pour que l'écran suive le son ; sonnerie de secours ; montée du volume.
 *                Le PCM est aussi couché sur la bande des effets (fx.h) ; quand un effet est demandé,
 *                c'est la tête de lecture de cette bande qui alimente la sortie.
 *
 * L'interface n'appelle que les fonctions radio_* : les commandes passent par une file vers la
 * tâche radio, l'état se lit par copie sous verrou.
 */
#include "radio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "accord.h"
#include "audio_out.h"
#include "btaudio.h"
#include "c100.h"
#include "clock.h"
#include "dab.h"
#include "fx.h"
#include "log.h"
#include "neaacdec.h"
#include "power.h"
#include "queue.h"
#include "replay.h"
#include "rpplayer.h"
#include "semphr.h"
#include "settings.h"
#include "slide.h"
#include "stations.h"
#include "task.h"
#include "timeshift.h"
#include "sons.h"
#include "tones.h"
#include "usbh_c100.h"

/* ------------------------------------------------------------------------------------------ */
/* État partagé                                                                               */

typedef enum { CMD_PLAY, CMD_STOP, CMD_SCAN, CMD_SCAN_CANCEL, CMD_TIMESYNC } cmd_type_t;
typedef struct {
    cmd_type_t type;
    uint16_t sid;
    bool reset;
} cmd_t;

static QueueHandle_t cmdq;
static SemaphoreHandle_t st_lock;
static radio_status_t status;

static volatile bool scan_cancel;
static volatile bool tone_on;
static volatile uint8_t tone_id;
static volatile bool tone_restart;

/* Son superposé (minuteur, essai) */
static volatile bool ov_on, ov_restart;
static volatile uint8_t ov_tone;
static volatile uint32_t ov_until;     /* échéance en ticks, 0 = sans fin */
static volatile bool paused;
static volatile bool live_req;         /* retour au direct demandé : traité par la tâche audio */
static volatile int32_t seek_req;      /* saut demandé, en secondes (cumul) : de même */
static volatile bool new_station;      /* la tâche audio doit repartir de zéro */
static volatile bool playing;          /* flux DAB+ en cours d'écriture dans le tampon différé */

/* Volume et montée progressive (tâche audio) */
static volatile uint8_t volume = 30;
static volatile bool muted;
static volatile uint8_t fade_target;
static volatile uint32_t fade_start, fade_ms;
/* Allumage et extinction en douceur (radio_soft_start, radio_fade_out) : un facteur de plus sur le volume,
 * qui n'y touche pas. Changé par l'interface et par la tâche audio : sous section critique. */
enum {
    EASE_NONE,
    EASE_ARMED,     /* allumage demandé : silence tant que rien ne sort */
    EASE_UP,        /* le son monte */
    EASE_DOWN,      /* le son descend */
    EASE_HUSH,      /* descendu : silence, en attendant l'arrêt */
    EASE_STOPPING,  /* arrêt demandé après une descente : silence jusqu'à ce qu'il soit fait */
};
static volatile uint8_t ease;
static volatile uint32_t ease_start;
static volatile uint16_t ease_ms;
#define EASE_HUSH_MAX_MS 3000u      /* descendu et jamais arrêté, ou arrêt qui n'aboutit pas : le son revient */

#define LOCK() xSemaphoreTake(st_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(st_lock)

/* Format compact d'une AU dans le tampon différé : index dans cette table */
static dab_sf_format_t formats[16];
static uint8_t fmt_byte(const dab_sf_format_t *f)
{
    return (uint8_t)(f->dac | f->sbr << 1 | f->ps << 2 | f->stereo << 3);
}

static uint8_t signal_quality(uint16_t s)
{
    if (s >= 3000)
        return 0;
    return (uint8_t)(100 - s / 30);
}

/* ------------------------------------------------------------------------------------------ */
/* Tâche radio                                                                                */

static dab_ensemble_t ens __attribute__((section(".sdram")));
static dab_sf_t sf;
static uint8_t fic[C100_FIC_LEN];
static uint8_t msc[C100_MSC_MAX];
static bool dongle_ready;
static bool usb_started;

static void on_au(void *ctx, const uint8_t *au, size_t len, const dab_sf_format_t *fmt)
{
    (void)ctx;
    uint8_t b = fmt_byte(fmt);
    formats[b] = *fmt;
    ts_write(au, (uint16_t)len, b);
}

static void set_state(radio_state_t s)
{
    LOCK();
    status.state = s;
    UNLOCK();
}

/* Traite la file de commandes sans attendre ; retourne true si une commande interrompt l'action */
static bool pending_cmd(cmd_t *c)
{
    return xQueueReceive(cmdq, c, 0) == pdTRUE;
}

/* Fait avancer la pile USB pendant `ms` */
static void usb_wait(uint32_t ms)
{
    TickType_t t0 = xTaskGetTickCount();
    do {
        usb_host_poll();
        vTaskDelay(1);
    } while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(ms));
}

/* Alimente et initialise le dongle. Retourne false si absent ou muet.
 *
 * Trois mises sous tension au plus. Poste du 26/12/2026 : le récepteur s'est tu, puis ne s'est plus
 * annoncé au démarrage suivant, ou s'est annoncé sans jamais répondre ; le poste disait « récepteur
 * absent » et rien ne le relançait, il fallait le débrancher. Après un échec, le 5 V est donc coupé
 * et l'hôte USB remis à zéro, 5 s puis 20 s, avant de réessayer : boîtier fermé, c'est tout ce qu'on
 * peut faire d'ici pour un récepteur planté. Seule l'extinction de la radio interrompt la relance : choisir
 * une autre station l'interrompait aussi, si bien qu'elle n'allait jamais au bout (même poste, 18:19). */
static volatile bool stop_asked;         /* radio_stop() demandé, pas encore exécuté */

/* Le circuit USB de la Discovery n'est remis à zéro que par une coupure de courant (usbh_c100.c). Au premier
 * allumage après un redémarrage du STM32 (mise à jour, chien de garde, erreur), il est donc remis dans son
 * état de mise sous tension par ses registres, avant de demander le 5 V ; de même à chaque relance. Après
 * une vraie mise sous tension, on n'y touche pas. Poste du 01/01/2027 : après une mise à jour, plus de 5 V
 * sur le port et plus de DAB+, trois relances comprises, jusqu'à ce qu'on débranche le poste. */
static bool phy_suspect;                 /* à remettre à zéro au prochain allumage du port */
static bool phy_checked;                 /* la cause du démarrage a été lue */

static bool cold_boot(void)
{
    const char *r = power_reset_text();
    return !strcmp(r, "mise sous tension") || !strcmp(r, "baisse de tension");
}

static bool dongle_on(void)
{
    static const uint16_t off_s[] = {0, 5, 20};
    char diag[180];
    if (dongle_ready && c100_present())
        return true;
    if (!phy_checked) {
        phy_suspect = !cold_boot();
        phy_checked = true;
    }
    dongle_ready = false;
    set_state(RADIO_STARTING);
    /* Une relance précédente a échoué (ou le port est allumé depuis un démarrage suspect) : le port repart de
     * zéro, pour que le circuit soit remis à zéro dès ce premier essai */
    if (phy_suspect && usb_started) {
        usb_host_shutdown();
        usb_started = false;
    }
    for (unsigned n = 0; n < sizeof off_s / sizeof off_s[0]; n++) {
        if (n) {
            usb_host_diag(diag, sizeof diag);
            LOGW("radio", "port USB : %s", diag);
            LOGW("radio", "récepteur %s : 5 V coupé %u s, puis nouvel essai (%u sur 3)",
                 usb_host_attached() ? "branché mais muet" : "absent", off_s[n], n + 1);
            phy_suspect = true;
            usb_host_shutdown();
            usb_started = false;
            TickType_t t0 = xTaskGetTickCount();
            while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(off_s[n] * 1000u) && !stop_asked)
                vTaskDelay(pdMS_TO_TICKS(20));
            if (stop_asked)
                break;
        }
        if (!usb_started) {
            usb_host_init(phy_suspect);
            usb_started = true;
        } else {
            usb_host_power(true);
        }
        /* Énumération : jusqu'à 15 s (le dongle met plusieurs secondes à démarrer) */
        TickType_t t0 = xTaskGetTickCount();
        while (!c100_present() && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(15000) && !stop_asked)
            usb_wait(10);
        for (int i = 0; c100_present() && i < 3 && !dongle_ready; i++)
            dongle_ready = c100_init();
        if (dongle_ready) {
            if (n)
                LOG("radio", "récepteur revenu à la mise sous tension n° %u", n + 1);
            phy_suspect = false;
            break;
        }
    }
    if (!dongle_ready) {
        if (stop_asked) {
            LOG("radio", "radio éteinte avant que le récepteur réponde");
        } else {
            usb_host_diag(diag, sizeof diag);
            LOGE("radio", "dongle absent ; port USB : %s", diag);
        }
        set_state(RADIO_ERROR);
        return false;
    }
    LOCK();
    status.dongle_fw = c100_fw();
    snprintf(status.dongle_id, sizeof status.dongle_id, "%s", c100_ident());
    UNLOCK();
    return true;
}

static void dongle_off(void)
{
    if (dongle_ready && c100_present())
        c100_stop();
    dongle_ready = false;
    if (usb_started)
        usb_host_power(false);
}

/* Heure DAB : on règle l'horloge en forme longue, ou au changement de minute en forme courte
 * (la FIG 0/10 courte est émise au début de chaque minute). */
static uint32_t last_time_seq;
static int64_t last_utc;
static void check_time(void)
{
    if (!ens.has_time || ens.time_seq == last_time_seq)
        return;
    last_time_seq = ens.time_seq;
    bool exact = ens.utc_long || (last_utc && ens.utc != last_utc);
    last_utc = ens.utc;
    /* Heure inconnue (après une coupure de courant) : le DAB la donne même si l'heure automatique
     * est désactivée, ce réglage ne protège qu'une heure réglée à la main */
    if (exact && (settings_get()->auto_time || !clock_is_set())) {
        int64_t now = clock_utc();
        clock_set_utc(ens.utc, ens.utc_ms, true);
        if (now < ens.utc - 2 || now > ens.utc + 2)
            LOG("radio", "heure réglée par le DAB (écart %ld s)", (long)(ens.utc - now));
    }
}

static void read_fic_if_ready(const c100_status_t *cs)
{
    if (cs->fic < C100_FIC_LEN || !c100_read_fic(fic))
        return;
    dab_fic_feed(&ens, fic, C100_FIC_LEN);
    check_time();
}

/* Lit le FIC jusqu'à un ensemble complet et stable (dabtest.py collect_fic) */
static uint16_t collect_fic(uint32_t timeout_ms, uint32_t settle_ms)
{
    dab_fic_init(&ens);
    uint32_t sig_sum = 0, sig_n = 0;
    TickType_t t0 = xTaskGetTickCount(), last_change = t0;
    uint32_t prev_ok = 0;
    int prev_n = 0;
    while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(timeout_ms) && !scan_cancel) {
        c100_status_t cs;
        if (!c100_status(&cs))
            break;
        sig_sum += cs.signal;
        sig_n++;
        if (cs.fic >= C100_FIC_LEN && c100_read_fic(fic)) {
            if (dab_fic_feed(&ens, fic, C100_FIC_LEN) || ens.n_services != prev_n) {
                last_change = xTaskGetTickCount();
                prev_n = ens.n_services;
            }
            if (dab_fic_complete(&ens) && xTaskGetTickCount() - last_change > pdMS_TO_TICKS(settle_ms))
                break;
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        (void)prev_ok;
    }
    return sig_n ? (uint16_t)(sig_sum / sig_n) : 0xFFFF;
}

static void fill_station(station_t *st, const dab_service_t *svc, uint32_t khz, uint8_t quality)
{
    memset(st, 0, sizeof *st);
    st->sid = svc->sid;
    st->eid = ens.eid;
    st->khz = khz;
    st->subch = (uint8_t)svc->subch;
    st->ascty = (uint8_t)svc->ascty;
    st->bitrate = ens.bitrate[svc->subch & 63];
    st->pty = svc->pty;
    st->signal = quality;
    if (svc->label[0])
        snprintf(st->label, sizeof st->label, "%s", svc->label);
    else
        snprintf(st->label, sizeof st->label, "%04X", svc->sid);
    snprintf(st->short_label, sizeof st->short_label, "%s", svc->short_label);
    snprintf(st->ensemble, sizeof st->ensemble, "%s", ens.label);
}

/* Scan de la bande III. Un même multiplex peut verrouiller sur des canaux voisins : on garde
 * le meilleur (taux de FIB valides, puis signal). */
#define SCAN_MAX_ENS 24
typedef struct {
    uint16_t eid;
    float score;
    int n;
    station_t list[48];
} scan_ens_t;
static scan_ens_t scan_found[SCAN_MAX_ENS] __attribute__((section(".sdram")));

/* Hors écoute : la commande qui attend reste dans la file */
static bool quiet_idle(uint32_t ms)
{
    usb_wait(ms);
    return scan_cancel || uxQueueMessagesWaiting(cmdq);
}

/* Une station déjà captée sur ce canal, ou NULL */
static const station_t *known_station(uint32_t khz)
{
    for (int i = 0; i < stations_count(); i++)
        if (stations_get(i)->khz == khz)
            return stations_get(i);
    return NULL;
}

/* Accord d'un canal pendant la recherche. Un canal vide répond en une seconde. Là où l'on a déjà capté, et
 * là où le tuner lit un signal, on ne se fie pas aux ordres : une écoute est lancée pour voir si le FIC
 * arrive (accord.h). Sur un canal inconnu elle porte sur un sous-canal pris au hasard ; on ne sait pas si
 * cela suffit au récepteur, le journal le dira. */
static bool scan_tune(uint32_t khz)
{
    const station_t *st = known_station(khz);
    accord_info_t acc = {0};
    accord_result_t r = ACCORD_NOTHING;
    for (int t = 0; t < (st ? 2 : 1) && !scan_cancel && r == ACCORD_NOTHING; t++)
        r = accord_fic(khz, st ? st->bitrate : 88, st ? st->subch : 1, t ? 10 : 5, st != NULL, quiet_idle, &acc);
    if (acc.detected || acc.waited)
        LOG("scan", "%4s : signal vu, %s (%u ordres, %lu ms, tuner %u)", dab_channel_name(khz),
            r == ACCORD_LOCKED ? (acc.waited ? "calé par l'écoute" : "calé par un ordre") : "non calé", acc.orders,
            (unsigned long)acc.ms, acc.signal);
    return r == ACCORD_LOCKED;
}

static void do_scan(bool reset)
{
    /* scan_cancel est remis à faux par send() en déposant la demande, pas ici : le récepteur met
     * plusieurs secondes à démarrer, et une annulation faite pendant ce temps ne doit pas se perdre */
    if (!dongle_on())
        return;
    int n_ens = 0, total = 0;
    LOCK();
    status.state = RADIO_SCANNING;
    status.scan_total = (uint8_t)dab_channel_count;
    status.scan_found = 0;
    status.scan_kept = false;
    status.sid = 0;
    UNLOCK();

    for (int i = 0; i < dab_channel_count && !scan_cancel; i++) {
        LOCK();
        status.scan_index = (uint8_t)i;
        UNLOCK();
        cmd_t c;
        if (xQueuePeek(cmdq, &c, 0) == pdTRUE && c.type != CMD_SCAN_CANCEL) {
            /* Une autre commande arrive : on abandonne, sans rien enregistrer. Une recherche
             * interrompue après « repartir de zéro » vidait sinon la liste des stations. */
            scan_cancel = true;
            break;
        }
        if (!scan_tune(dab_channels[i].khz)) {
            LOG("scan", "%4s -", dab_channels[i].name);
            continue;
        }
        uint16_t sig = collect_fic(5000, 1000);
        float ratio = (float)ens.fib_ok / (float)(ens.fib_ok + ens.fib_bad ? ens.fib_ok + ens.fib_bad : 1);
        const dab_service_t *svcs[48];
        int n = dab_fic_audio_services(&ens, svcs, 48);
        LOG("scan", "%4s verrouillé %-16s EId=%04X %d services FIB %d%% signal=%u", dab_channels[i].name, ens.label,
            ens.eid, n, (int)(ratio * 100), sig);
        if (!ens.has_eid)
            continue;
        float score = ratio * 10000.0f - (float)sig;
        scan_ens_t *e = NULL;
        for (int k = 0; k < n_ens; k++)
            if (scan_found[k].eid == ens.eid)
                e = &scan_found[k];
        if (e && e->score >= score)
            continue;
        if (!e) {
            if (n_ens == SCAN_MAX_ENS)
                continue;
            e = &scan_found[n_ens++];
        } else {
            total -= e->n;
        }
        e->eid = ens.eid;
        e->score = score;
        e->n = 0;
        for (int k = 0; k < n; k++) {
            if (svcs[k]->ascty != 63 || svcs[k]->subch < 0 || !ens.bitrate[svcs[k]->subch])
                continue;  /* seul le DAB+ est pris en charge */
            fill_station(&e->list[e->n++], svcs[k], dab_channels[i].khz, signal_quality(sig));
        }
        total += e->n;
        LOCK();
        status.scan_found = (uint16_t)total;
        UNLOCK();
    }

    if (!scan_cancel && total == 0) {
        /* Rien capté : antenne repliée ou débranchée, mauvais endroit. Les stations connues restent,
         * même après « repartir de zéro » : une recherche vide effaçait tout (poste du 25/12/2026,
         * 49 stations perdues), et il n'y avait alors plus rien à écouter là où ça capte. */
        LOG("scan", "aucune station captée : les %d stations connues sont gardées", stations_count());
        LOCK();
        status.scan_kept = stations_count() > 0;
        UNLOCK();
    } else if (!scan_cancel) {
        if (reset)
            stations_clear();
        for (int k = 0; k < n_ens; k++)
            stations_merge_ensemble(scan_found[k].eid, scan_found[k].list, scan_found[k].n);
        stations_save();
        LOG("scan", "%d stations enregistrées", stations_count());
    } else {
        LOG("scan", "annulé");
    }
    c100_stream(false);
    set_state(RADIO_OFF);
}

/* Attente entre deux regards sur l'état du récepteur, pendant un accord (accord.h) */
#define STEP_BETWEEN_MS 50u
static cmd_t *accord_next;
static bool accord_idle(uint32_t ms)
{
    usb_wait(ms);
    return pending_cmd(accord_next);
}

/* Essaie jusqu'à ce que le son de cette station arrive. ACCORD_CANCELLED : une commande est dans *next ;
 * ACCORD_MUTE : plus de récepteur. */
static accord_result_t accord_station(const station_t *s, cmd_t *next, accord_info_t *acc, unsigned *tries)
{
    LOG("radio", "accord %s %s (%lu kHz), sous-canal %u, %u kbit/s", s->label, dab_channel_name(s->khz), (unsigned long)s->khz,
        s->subch, s->bitrate);
    accord_next = next;
    *tries = 0;
    for (;;) {
        ++*tries;
        accord_how_t how = accord_how(*tries, c100_khz() == s->khz);
        accord_result_t r = accord_try(s->khz, s->bitrate, s->subch, how, accord_idle, acc);
        if (r == ACCORD_LOCKED || r == ACCORD_CANCELLED)
            return r;
        /* les huit premiers essais manqués en détail, puis un sur dix */
        if (*tries <= 8 || *tries % 10 == 0)
            LOG("radio", "essai %u sur %s sans verrouiller (%s) : %lu ms, dont %u ordres en %lu ms ; réponse %02x %02x %02x %02x, tuner %u%s",
                *tries, dab_channel_name(s->khz), accord_name(acc->how), (unsigned long)acc->ms, acc->orders,
                (unsigned long)acc->orders_ms, acc->reply[0], acc->reply[1], acc->reply[2], acc->reply[3], acc->signal,
                r == ACCORD_MUTE ? " ; il ne répond plus" : "");
        set_state(RADIO_NO_SIGNAL);
        if (accord_idle(STEP_BETWEEN_MS))
            return ACCORD_CANCELLED;
        if (r == ACCORD_MUTE)
            dongle_ready = false;       /* branché mais muet : dongle_on() le réinitialise, ou le relance */
        if (!dongle_ready || !c100_present()) {
            if (!dongle_on())
                return ACCORD_MUTE;
            set_state(RADIO_NO_SIGNAL);
        }
    }
}

/* Lecture d'une station : boucle jusqu'à la prochaine commande, rendue dans *next (true),
 * ou abandon sur erreur (false). */
static bool do_play(uint16_t sid, cmd_t *next)
{
    const station_t *st = stations_find(sid);
    if (!st) {
        LOGW("radio", "station %04X inconnue", sid);
        return false;
    }
    station_t s = *st;
    LOCK();
    status.sid = s.sid;
    snprintf(status.label, sizeof status.label, "%s", s.label);
    snprintf(status.ensemble, sizeof status.ensemble, "%s", s.ensemble);
    snprintf(status.channel, sizeof status.channel, "%s", dab_channel_name(s.khz));
    status.pty = s.pty;
    status.bitrate = s.bitrate;
    status.dls[0] = status.artist[0] = status.title[0] = 0;
    status.dls_seq++;
    status.format[0] = 0;
    UNLOCK();
    settings_get()->last_sid = sid;
    settings_save();

    if (!dongle_on())
        return false;

    playing = false;
    new_station = true;
    ts_reset();
    dab_fic_init(&ens);
    last_time_seq = 0;
    last_utc = 0;

    unsigned tries;
    accord_info_t acc;
    set_state(RADIO_TUNING);
    accord_result_t tuned = accord_station(&s, next, &acc, &tries);
    if (tuned != ACCORD_LOCKED)
        return tuned == ACCORD_CANCELLED;

    dab_sf_init(&sf, s.bitrate, on_au, NULL);
    playing = true;
    set_state(RADIO_PLAYING);
    uint16_t cif = (uint16_t)(s.bitrate * 3);
    uint16_t chunk = (uint16_t)(C100_MSC_MAX / cif * cif);
    TickType_t last_report = xTaskGetTickCount(), last_data = last_report;
    uint32_t errors = 0;
    /* Réception écrite dans le journal : au verrouillage, puis quand elle change nettement, et toutes
     * les dix minutes. C'est le seul moyen de la connaître sur un poste fermé. */
    struct {
        TickType_t at;
        int quality;                    /* dernière écrite, -1 = aucune */
        bool lost;
        uint32_t au_ok, au_bad, rs_failed, sync_lost;
    } rx = {.at = last_report, .quality = -1};

    bool got_cmd = false;
    for (;;) {
        if (pending_cmd(next)) {
            got_cmd = true;
            break;
        }
        c100_status_t cs;
        if (!c100_status(&cs)) {
            if (++errors > 20 || !c100_present()) {
                LOGW("radio", "dongle perdu, réinitialisation");
                playing = false;
                dongle_ready = false;
                if (!dongle_on())
                    break;
                errors = 0;
                tuned = accord_station(&s, next, &acc, &tries);
                got_cmd = tuned == ACCORD_CANCELLED;
                if (tuned != ACCORD_LOCKED)
                    break;
                playing = true;
            }
            continue;
        }
        errors = 0;
        read_fic_if_ready(&cs);
        if (cs.msc >= cif) {
            uint16_t n = cs.msc < chunk ? (uint16_t)(cs.msc / cif * cif) : chunk;
            int got = c100_read_msc(msc, n);
            if (got > 0) {
                dab_sf_feed(&sf, msc, (size_t)got);
                last_data = xTaskGetTickCount();
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(8));
        }

        TickType_t now = xTaskGetTickCount();
        if (now - last_report >= pdMS_TO_TICKS(500)) {
            last_report = now;
            const dab_service_t *svc = dab_fic_find(&ens, s.sid);
            LOCK();
            status.signal = signal_quality(cs.signal);
            status.au_ok = sf.stats.au_ok;
            status.au_bad = sf.stats.au_bad;
            status.rs_fixed = sf.stats.rs_fixed;
            status.rs_failed = sf.stats.rs_failed;
            status.sync_lost = sf.stats.sync_lost;
            snprintf(status.format, sizeof status.format, "%s", sf.stats.format);
            if (svc && svc->pty)
                status.pty = svc->pty;
            bool no_signal = now - last_data > pdMS_TO_TICKS(3000);
            status.state = no_signal ? RADIO_NO_SIGNAL : RADIO_PLAYING;
            UNLOCK();
            int q = signal_quality(cs.signal);
            bool first = rx.quality < 0 && now - rx.at >= pdMS_TO_TICKS(2000);
            bool moved = rx.quality >= 0 && abs(q - rx.quality) >= 15 && now - rx.at >= pdMS_TO_TICKS(15000);
            bool flipped = rx.quality >= 0 && no_signal != rx.lost;
            if (first || moved || flipped || (rx.quality >= 0 && now - rx.at >= pdMS_TO_TICKS(600000))) {
                if (first)
                    LOG("radio", "réception %s %s : verrouillé au %u%s essai (%s%s, %lu ms), qualité %d/100 (chiffre du tuner %u, 0 = parfait), %lu FIB lus",
                        s.label, dab_channel_name(s.khz), tries, tries == 1 ? "er" : "e", accord_name(acc.how),
                        acc.waited ? ", pendant l'écoute" : "", (unsigned long)acc.ms, q, cs.signal,
                        (unsigned long)ens.fib_ok);
                else
                    LOG("radio", "réception %s %s : %squalité %d/100 (tuner %u) ; depuis la dernière ligne, trames %lu bonnes, %lu fausses, "
                        "%lu non corrigées, %lu pertes de synchro",
                        s.label, dab_channel_name(s.khz), flipped ? (no_signal ? "plus de données, " : "données revenues, ") : "", q,
                        cs.signal, (unsigned long)(sf.stats.au_ok - rx.au_ok), (unsigned long)(sf.stats.au_bad - rx.au_bad),
                        (unsigned long)(sf.stats.rs_failed - rx.rs_failed), (unsigned long)(sf.stats.sync_lost - rx.sync_lost));
                rx.at = now;
                rx.quality = q;
                rx.lost = no_signal;
                rx.au_ok = sf.stats.au_ok;
                rx.au_bad = sf.stats.au_bad;
                rx.rs_failed = sf.stats.rs_failed;
                rx.sync_lost = sf.stats.sync_lost;
            }
        }
    }
    playing = false;
    return got_cmd;
}

/* Pas quiet_idle() : scan_cancel reste vrai après une recherche annulée, jusqu'à la suivante, et la remise
 * à l'heure s'arrêtait alors après un seul ordre d'accord */
static bool sync_idle(uint32_t ms)
{
    usb_wait(ms);
    return uxQueueMessagesWaiting(cmdq) != 0;
}

/* Lecture de l'heure seule (nuit) : on écoute le FIC jusqu'à un réglage exact */
static void do_time_sync(void)
{
    const settings_t *set = settings_get();
    const station_t *st = stations_find(set->last_sid);
    if (!st && stations_count())
        st = stations_get(0);
    if (!st || !dongle_on())
        goto off;
    set_state(RADIO_TUNING);
    accord_info_t acc = {0};
    accord_result_t r = ACCORD_NOTHING;
    for (int t = 0; t < 3 && r == ACCORD_NOTHING; t++)
        r = accord_fic(st->khz, st->bitrate, st->subch, t ? 10 : 1, true, sync_idle, &acc);
    if (r != ACCORD_LOCKED) {
        LOGW("radio", "remise à l'heure : %s non verrouillé (tuner %u)", dab_channel_name(st->khz), acc.signal);
        goto off;
    }
    dab_fic_init(&ens);
    last_time_seq = 0;
    last_utc = 0;
    int64_t before = clock_last_dab_sync();
    TickType_t t0 = xTaskGetTickCount();
    while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(70000) && clock_last_dab_sync() == before) {
        if (uxQueueMessagesWaiting(cmdq))
            break;
        c100_status_t cs;
        if (!c100_status(&cs))
            break;
        if (cs.fic >= C100_FIC_LEN)
            read_fic_if_ready(&cs);
        else
            vTaskDelay(pdMS_TO_TICKS(20));
    }
    LOG("radio", "remise à l'heure %s", clock_last_dab_sync() != before ? "faite" : "impossible (heure non diffusée)");
off:
    dongle_off();
    set_state(RADIO_OFF);
}

static void radio_task(void *arg)
{
    (void)arg;
    cmd_t c;
    bool have = false;
    for (;;) {
        if (!have && xQueueReceive(cmdq, &c, pdMS_TO_TICKS(20)) != pdTRUE) {
            if (usb_started)
                usb_host_poll();
            continue;
        }
        have = false;
        switch (c.type) {
        case CMD_PLAY:
            have = do_play(c.sid, &c);
            break;
        case CMD_STOP:
            stop_asked = false;
            playing = false;
            dongle_off();
            LOCK();
            status.state = RADIO_OFF;
            status.sid = 0;
            UNLOCK();
            break;
        case CMD_SCAN:
            playing = false;
            do_scan(c.reset);
            break;
        case CMD_SCAN_CANCEL:
            break;
        case CMD_TIMESYNC:
            if (status.state == RADIO_OFF || status.state == RADIO_ERROR)
                do_time_sync();
            break;
        }
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Tâche audio                                                                                */

static dab_pad_t pad __attribute__((section(".sdram")));
static uint8_t au_buf[TS_AU_MAX];
static int16_t stereo[2048 * 2];

#define LIVE_LATENCY_MS 600    /* retard visé en direct (PCM + AU en attente) */
#define PCM_TARGET_MS 300      /* PCM décodé d'avance ; le reste attend sous forme d'AU */

static void on_dls(void *ctx, const char *text, const char *artist, const char *title)
{
    (void)ctx;
    LOCK();
    snprintf(status.dls, sizeof status.dls, "%s", text);
    snprintf(status.artist, sizeof status.artist, "%s", artist ? artist : "");
    snprintf(status.title, sizeof status.title, "%s", title ? title : "");
    status.dls_seq++;
    UNLOCK();
}

static void on_slide(void *ctx, dab_slide_type_t type, const uint8_t *data, size_t len, const char *name)
{
    (void)ctx;
    (void)name;
    if (slide_submit(type == DAB_SLIDE_PNG, data, len)) {
        LOCK();
        status.slide_seq++;
        UNLOCK();
    }
}

/* Passe d'un état du fondu à un autre, sauf si l'interface en a décidé autrement entre-temps */
static bool ease_step(uint8_t from, uint8_t to)
{
    bool ok;
    taskENTER_CRITICAL();
    ok = ease == from;
    if (ok) {
        ease = to;
        ease_start = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
    return ok;
}

/* Le volume `v`, vu à travers le fondu d'allumage ou d'extinction (tâche audio) */
static uint8_t eased(uint8_t v)
{
    /* lu d'un bloc : l'interface peut le changer entre deux de ces trois lectures */
    taskENTER_CRITICAL();
    uint8_t e = ease;
    uint32_t t = xTaskGetTickCount() - ease_start, ms = ease_ms ? ease_ms : 1;
    taskEXIT_CRITICAL();
    switch (e) {
    case EASE_ARMED:
        if (audio_out_level())
            ease_step(EASE_ARMED, EASE_UP);     /* le premier son sort : la montée part d'ici */
        return 0;
    case EASE_UP:
        if (t < ms)
            return (uint8_t)((uint32_t)v * t / ms);
        ease_step(EASE_UP, EASE_NONE);
        return v;
    case EASE_DOWN:
        if (t < ms)
            return (uint8_t)((uint32_t)v * (ms - t) / ms);
        ease_step(EASE_DOWN, EASE_HUSH);
        return 0;
    case EASE_HUSH:
        if (t >= EASE_HUSH_MAX_MS && ease_step(EASE_HUSH, EASE_NONE))
            LOGW("audio", "extinction en douceur sans arrêt derrière : le son revient");
        return 0;
    case EASE_STOPPING:
        /* Le silence dure jusqu'à ce que plus rien ne joue. Ce qui attendait encore d'être joué (une bonne
         * demi-seconde de direct, davantage en différé) est jeté : il ressortirait sinon à plein volume,
         * après le fondu. Le prochain allumage repart de toute façon d'un tampon vide. */
        if (((status.state == RADIO_OFF || status.state == RADIO_ERROR) && !replay_audio_active()) || t >= EASE_HUSH_MAX_MS) {
            ts_seek_back(0);
            audio_out_flush();
            ease_step(EASE_STOPPING, EASE_NONE);
        }
        return 0;
    default:
        return v;
    }
}

static void apply_volume(void)
{
    uint8_t v = volume;
    if (fade_ms) {
        uint32_t t = xTaskGetTickCount() - fade_start;
        if (t >= fade_ms) {
            fade_ms = 0;
            volume = v = fade_target;
        } else {
            v = (uint8_t)((uint32_t)fade_target * t / fade_ms);
        }
    }
    v = eased(v);           /* (avance aussi en sourdine : le fondu ne reste pas en plan) */
    audio_out_volume(muted ? 0 : v);
}

/* Sonneries, voie principale (réveil) et voie superposée : une sonnerie du poste (tones.c) ou un
 * fichier de l'utilisateur (sons.c), qui cède la place à la cloche s'il ne se lit pas */
static ring_voice_t main_gen __attribute__((section(".sdram")));
static ring_voice_t ov_gen __attribute__((section(".sdram")));
static int16_t tone_buf[480 * 2];

static void tone_fill(void)
{
    if (tone_restart) {
        tone_restart = false;
        ring_voice_init(&main_gen, tone_id, audio_out_rate());
    }
    while (audio_out_free() > 480 && audio_out_level() < 9600) {
        memset(tone_buf, 0, sizeof tone_buf);
        ring_voice_render(&main_gen, tone_buf, 480, 1.0f);
        audio_out_write(tone_buf, 480);
    }
}

static void overlay_fill(void)
{
    if (ov_on && ov_until && (int32_t)(xTaskGetTickCount() - ov_until) >= 0)
        ov_on = false;
    if (!ov_on)
        return;
    if (ov_restart) {
        ov_restart = false;
        audio_out_overlay_flush();
        ring_voice_init(&ov_gen, ov_tone, audio_out_rate());
    }
    while (audio_out_overlay_level() < 4800) {   /* 100 ms d'avance */
        memset(tone_buf, 0, sizeof tone_buf);
        ring_voice_render(&ov_gen, tone_buf, 480, 1.0f);
        audio_out_overlay_write(tone_buf, 480);
    }
}

/* Effets (fx.h) : tampon de sortie court, pour que le geste s'entende aussitôt, et bande décodée
 * une demi-seconde en avance sur la tête de lecture */
#define FX_RING_MS 50
#define FX_AHEAD_MS 500
static int16_t fx_buf[256 * 2];

static NeAACDecHandle dec;
static int cur_fmt = -1;
static uint32_t frames_per_au = 1920, out_rate = 48000;

void radio_aac_release(void)
{
    if (dec)
        NeAACDecClose(dec);
    dec = NULL;
    cur_fmt = -1;
}

/* Décode l'AU suivante de la file différée. Retourne le nombre de trames stéréo, et dans *pcm le son,
 * valable jusqu'à l'appel suivant ; 0 s'il n'y a rien à lire (*empty vrai) ou si l'AU est inutilisable. */
static uint32_t decode_next(int16_t **pcm_out, bool *empty)
{
    uint8_t f;
    uint16_t len = ts_read(au_buf, &f);
    *empty = !len;
    if (!len)
        return 0;
    if (f != cur_fmt) {
        if (dec)
            NeAACDecClose(dec);
        dec = NeAACDecOpen();
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(dec);
        cfg->outputFormat = FAAD_FMT_16BIT;
        cfg->downMatrix = 0;
        NeAACDecSetConfiguration(dec, cfg);
        uint8_t asc[4];
        size_t n = dab_sf_asc(&formats[f], asc);
        unsigned long rate;
        unsigned char ch;
        if ((signed char)NeAACDecInit2(dec, asc, (unsigned long)n, &rate, &ch) < 0) {
            LOGE("audio", "FAAD2 refuse le format %02x", f);
            vTaskDelay(pdMS_TO_TICKS(100));
            return 0;
        }
        cur_fmt = f;
        out_rate = formats[f].out_rate;
        frames_per_au = 960 * (formats[f].sbr ? 2 : 1);
        audio_out_set_rate(out_rate);
        if (fx_rate() != out_rate)
            fx_tape_reset(out_rate);    /* la bande est à la fréquence de sortie */
        LOG("audio", "décodeur : %lu Hz, %u canaux (ASC %u octets)", rate, ch, (unsigned)n);
    }
    NeAACDecFrameInfo info;
    int16_t *pcm = NeAACDecDecode(dec, &info, au_buf, len);
    dab_pad_feed_au(&pad, au_buf, len);
    if (info.error || !pcm || !info.samples)
        return 0;
    uint32_t frames = info.samples / info.channels;
    if (frames > 2048)
        frames = 2048;
    if (info.channels == 1) {
        for (uint32_t i = 0; i < frames; i++)
            stereo[2 * i] = stereo[2 * i + 1] = pcm[i];
        pcm = stereo;
    }
    *pcm_out = pcm;
    return frames;
}

/* La bande des effets et la file différée vont ensemble : la bande est ce que le décodeur a tiré de
 * la file, dans l'ordre. Deux règles la tiennent juste. Quand le lecteur de la file recule pour
 * décoder de nouveau ce qui n'a pas été entendu (pause), la bande recule d'autant de trames. Quand
 * il saute ailleurs (retour au direct, saut au-delà de ce que la bande contient), la bande est
 * coupée : la suite n'est plus dans la continuité de ce qui précède, et rien n'y retourne. */

/* Le lecteur de la file saute ailleurs : le son en attente est jeté, la bande est coupée */
static void drop_and_cut(void)
{
    audio_out_trim(0);
    audio_out_flush();
    fx_tape_cut();
}

/* Saut de `seconds` secondes (négatif : en arrière) dans l'écoute de la radio */
static void do_seek(int32_t seconds, bool fx_on)
{
    int32_t fpa = (int32_t)frames_per_au, rate = (int32_t)out_rate;
    if (fx_on) {
        /* Effets en service : la tête saute sur la bande, sans rien décoder de nouveau, tant que la
         * bande contient l'endroit visé. Au-delà, la file différée fait le reste du chemin : la tête
         * est alors au bout de la bande (en avant) ou à `fx_ahead()` trames de lui (en arrière). */
        int32_t rest = fx_jump(seconds * rate);
        if (rest > 0) {
            uint32_t skip = (uint32_t)(rest / fpa), d = ts_delay_aus();
            ts_seek_back(d > skip ? d - skip : 0);
            fx_tape_cut();
        } else if (rest < 0) {
            ts_seek_back(ts_delay_aus() + (fx_ahead() + (uint32_t)-rest) / frames_per_au);
            fx_tape_cut();
        }
        return;
    }
    /* Le son en attente dans le tampon de sortie n'a pas été entendu : il compte dans le retard */
    int32_t back = (int32_t)ts_delay_aus() + (int32_t)(audio_out_level() / frames_per_au) - seconds * rate / fpa;
    drop_and_cut();
    ts_seek_back(back > 0 ? (uint32_t)back : 0);
}

/* Le retard sur le direct a été demandé : pause, saut en arrière, effets. Sinon c'est un retard subi : la tâche
 * audio n'a pas tourné pendant une seconde (un secteur de la mémoire flash qui s'efface suspend les lectures de
 * la banque 2, storage_flash.c), les unités audio se sont entassées dans la file, et le poste se retrouvait
 * 1,2 s derrière le direct sans rien pour le ramener : à ce seuil exact, l'écran passait sans fin de « EN
 * DIRECT » à « −00:01 » (poste du 29/12/2026, après la sauvegarde du retard de l'enceinte). Un retard subi
 * ne s'affiche pas, et le poste revient de lui-même au direct au bout d'une seconde. De même effets en service,
 * quand aucun ne déplace la tête (mode Ambient, fenêtre seulement ouverte). Sans matériel : make -C tests/effets. */
static bool late_wanted;
static uint32_t late_since;     /* depuis quand le poste est en retard sans qu'on l'ait demandé ; 0 : il ne l'est pas */
#define LATE_UNWANTED_MS 1000u

static void late_want(void)
{
    late_wanted = true;
    late_since = 0;
}

/* À chaque régulation (toutes les 100 ms). `live` : le poste est au direct ; `can` : il joue, à vitesse normale ;
 * `ms` : son retard. Rend vrai si ce retard est à montrer. */
static bool late_step(bool live, bool can, uint32_t now, uint32_t ms)
{
    if (live) {
        late_wanted = false;    /* revenu au direct : par la touche, une autre station, ou de lui-même */
        late_since = 0;
    } else if (!late_wanted && can) {
        if (!late_since) {
            late_since = now ? now : 1u;
        } else if (now - late_since >= pdMS_TO_TICKS(LATE_UNWANTED_MS)) {
            LOG("radio", "retard de %lu ms pris sans qu'on l'ait demandé : retour au direct", (unsigned long)ms);
            late_since = 0;
            live_req = true;    /* au tour suivant, comme la touche « DIRECT » */
        }
    } else {
        late_since = 0;
    }
    (void)ms;                   /* (pour le journal) */
    return !live && late_wanted;
}

static void audio_task(void *arg)
{
    (void)arg;
    bool prebuffer = true, was_tone = false, was_paused = false, fx_on = false;
    enum { SRC_RADIO, SRC_PHONE, SRC_REPLAY } src = SRC_RADIO;
    uint32_t last_reg = 0;
    dab_pad_init(&pad, &(dab_pad_callbacks_t){on_dls, on_slide, NULL});

    for (;;) {
        apply_volume();
        overlay_fill();

        if (tone_on) {
            if (!was_tone) {
                audio_out_flush();
                audio_out_regulate(0, 0);
                was_tone = true;
                fx_on = false;
                fx_disengage();
            }
            tone_fill();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (was_tone) {
            /* après une sonnerie (minuteur), la radio reprend en direct */
            audio_out_flush();
            ts_seek_back(0);
            fx_tape_cut();
            was_tone = false;
            prebuffer = true;
        }

        /* Son du téléphone (Bluetooth) ou émission en replay : ils prennent la place de la radio
         * tant qu'ils durent. La réception DAB continue et remplit le tampon différé. Un téléphone
         * qui joue pendant un replay passe devant ; le replay attend et reprend où il en était. */
        int want = btaudio_active() ? SRC_PHONE : replay_audio_active() ? SRC_REPLAY : SRC_RADIO;
        if (want != SRC_RADIO) {
            if (src != want) {
                audio_out_flush();
                audio_out_regulate(0, 0);
                audio_out_set_rate(48000);
                src = want;
                fx_on = false;      /* les effets ne portent que sur la radio */
                fx_disengage();
                LOG("audio", "source : %s", src == SRC_PHONE ? "Bluetooth" : "replay");
            }
            if (src == SRC_PHONE)
                btaudio_pump();
            else
                replay_audio_pump();
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (src != SRC_RADIO) {
            /* fin du flux : la radio reprend en direct */
            replay_audio_release();
            audio_out_flush();
            audio_out_regulate(0, 0);
            audio_out_set_rate(out_rate);
            ts_seek_back(0);
            fx_tape_cut();
            src = SRC_RADIO;
            prebuffer = true;
            LOG("audio", "source : radio");
        }

        if (new_station) {
            new_station = false;
            audio_out_flush();
            dab_pad_reset(&pad);
            cur_fmt = -1;
            prebuffer = true;
            paused = false;
            /* la bande des effets repart vide : boucle et lecture à l'envers tombent d'elles-mêmes */
            fx_on = false;
            fx_disengage();
            fx_tape_reset(out_rate);
            live_req = false;
            seek_req = 0;
        }

        /* Demandes de l'interface : retour au direct, saut de quelques secondes */
        if (live_req) {
            live_req = false;
            ts_seek_back(0);
            paused = false;
            if (fx_on)
                fx_tape_cut();      /* les 50 ms en attente finissent de jouer */
            else
                drop_and_cut();
        }
        if (seek_req) {
            taskENTER_CRITICAL();
            int32_t seconds = seek_req;
            seek_req = 0;
            taskEXIT_CRITICAL();
            if (seconds < 0)
                late_want();            /* (un saut en avant ne fait que réduire un retard déjà voulu) */
            do_seek(seconds, fx_on);
        }

        /* Effets : la sortie est alimentée par la tête de lecture de la bande, la bande par le
         * décodeur, une demi-seconde en avance. La pause y arrête la tête, et la file différée garde
         * le retard pris, quel que soit l'effet. */
        if (fx_wanted()) {
            if (paused || fx_shifts())
                late_want();            /* (pause, vitesse, envers, boucle, scratch : le retard qui en sort est voulu) */
            if (!fx_on) {
                /* Le son qui attend dans le tampon de sortie (0,3 s) retarderait chaque geste : on
                 * n'en garde que 50 ms, et la tête se place sur la bande là où il s'arrête. Cela ne
                 * s'entend pas. */
                fx_set_hold(paused);
                fx_engage(audio_out_trim(out_rate * FX_RING_MS / 1000));
                fx_on = true;
                was_paused = false;
                /* le moteur attend lui-même d'avoir de quoi tenir : une attente en cours ici ne
                 * doit pas ressurgir, périmée, quand il rendra la main */
                prebuffer = false;
                LOG("audio", "effets : en service");
            }
            fx_set_hold(paused);
            fx_set_reserve(ts_delay_aus() * frames_per_au);
            while (audio_out_level() < out_rate * FX_RING_MS / 1000) {
                fx_render(fx_buf, 256);
                audio_out_write(fx_buf, 256);
            }
            bool idle = true;
            if (fx_ahead() < out_rate * FX_AHEAD_MS / 1000) {
                int16_t *pcm;
                bool empty;
                uint32_t frames = decode_next(&pcm, &empty);
                if (frames)
                    fx_tape_write(pcm, frames);
                idle = empty;
            }
            uint32_t now = xTaskGetTickCount();
            if (now - last_reg >= 100) {
                last_reg = now;
                /* Retard sur le direct : ce qui attend en sortie, sur la bande et dans la file */
                uint32_t total = audio_out_level() + fx_ahead() + ts_delay_aus() * frames_per_au;
                bool live = total < out_rate / 1000 * 2 * LIVE_LATENCY_MS;
                if (live && playing && fx_steady())
                    audio_out_regulate(total, out_rate * LIVE_LATENCY_MS / 1000);
                else
                    audio_out_regulate(0, 0);
                bool shown = late_step(live && !paused, playing && fx_steady(), now, total * 1000u / out_rate);
                LOCK();
                status.paused = paused;
                status.delay_s = shown || paused ? total / out_rate : 0;
                status.buffer_s = ts_buffered_aus() * frames_per_au / out_rate;
                UNLOCK();
            }
            /* La main aux autres tâches à chaque tour, même quand la bande est à remplir : l'écran
             * doit pouvoir lire le doigt, la radio recevoir. Un tour décode 40 ms de son : avec 1 ms
             * de pause, la bande se remplit encore plusieurs fois plus vite qu'elle ne se lit. */
            vTaskDelay(pdMS_TO_TICKS(idle ? 2 : 1));
            continue;
        }
        if (fx_on) {
            fx_on = false;
            uint32_t ahead = fx_ahead();
            if (!paused && ahead <= out_rate * 3 / 2 && audio_out_free() > ahead + 4096) {
                /* Ce qui est décodé devant la tête passe tel quel dans le tampon de sortie : la sortie
                 * des effets ne s'entend pas non plus */
                uint32_t n;
                while ((n = fx_drain(fx_buf, 256)) != 0)
                    audio_out_write(fx_buf, n);
            } else {
                /* Tête loin du bout de la bande (pause, retour d'une lecture à l'envers) : ce qui
                 * n'a pas été entendu sera décodé de nouveau. La file différée recule d'un nombre
                 * entier d'unités, la bande d'autant de trames. */
                uint32_t back = (ahead + (paused ? 0 : audio_out_level())) / frames_per_au;
                audio_out_trim(0);
                audio_out_flush();
                fx_tape_rewind(back * frames_per_au);
                ts_seek_back(ts_delay_aus() + back);
            }
            fx_disengage();
            LOG("audio", "effets : hors service");
        }

        if (paused) {
            late_want();
            if (!was_paused) {
                /* On reprendra exactement là où l'on s'est arrêté : le PCM déjà décodé est jeté,
                 * le lecteur du tampon différé recule d'autant, et la bande des effets avec lui */
                uint32_t back = audio_out_trim(0) / frames_per_au;
                audio_out_flush();
                audio_out_regulate(0, 0);
                fx_tape_rewind(back * frames_per_au);
                ts_seek_back(ts_delay_aus() + back);
                was_paused = true;
            }
            /* l'interface doit voir la pause et le retard qui grandit */
            uint32_t ms_per_au = frames_per_au * 1000 / out_rate;
            LOCK();
            status.paused = true;
            status.delay_s = ts_delay_aus() * ms_per_au / 1000;
            status.buffer_s = ts_buffered_aus() * ms_per_au / 1000;
            UNLOCK();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (was_paused) {
            was_paused = false;
            prebuffer = true;
            LOCK();
            status.paused = false;
            UNLOCK();
        }

        uint32_t au_ms = frames_per_au * 1000 / out_rate;
        uint32_t target = out_rate * PCM_TARGET_MS / 1000;
        if (prebuffer) {
            /* Au démarrage (ou après une reprise), on attend d'avoir de quoi tenir */
            if (ts_delay_aus() * au_ms < LIVE_LATENCY_MS) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            prebuffer = false;
        }

        if (audio_out_level() < target && audio_out_free() > 4096) {
            int16_t *pcm;
            bool empty;
            uint32_t frames = decode_next(&pcm, &empty);
            if (!frames) {
                if (empty) {
                    if (audio_out_level() == 0 && playing)
                        prebuffer = true;   /* plus rien : on rebufferise pour éviter les hachures */
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                continue;
            }
            audio_out_write(pcm, frames);
            fx_tape_write(pcm, frames);     /* et sur la bande des effets, pour qui voudra y revenir */
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        /* Régulation de dérive en direct : retard total = PCM + AU en attente */
        uint32_t now = xTaskGetTickCount();
        if (now - last_reg >= 100) {
            last_reg = now;
            bool live = ts_delay_aus() * au_ms < 2 * LIVE_LATENCY_MS;
            if (live && playing && !prebuffer) {
                uint32_t total = audio_out_level() + ts_delay_aus() * frames_per_au;
                audio_out_regulate(total, out_rate * LIVE_LATENCY_MS / 1000);
            } else {
                audio_out_regulate(0, 0);
            }
            /* Retard subi (plus haut, late_wanted) : pas affiché, et rattrapé d'un coup s'il dure */
            uint32_t late_ms = ts_delay_aus() * au_ms + audio_out_level() * 1000 / out_rate;
            bool shown = late_step(live, playing && !prebuffer, now, late_ms);
            LOCK();
            status.paused = paused;
            status.delay_s = shown ? late_ms / 1000 : 0;
            status.buffer_s = ts_buffered_aus() * au_ms / 1000;
            UNLOCK();
        }
    }
}

/* ------------------------------------------------------------------------------------------ */
/* API                                                                                        */

void radio_init(void)
{
    cmdq = xQueueCreate(8, sizeof(cmd_t));
    st_lock = xSemaphoreCreateMutex();
    memset(&status, 0, sizeof status);
    status.state = RADIO_OFF;
    volume = settings_get()->volume;
    status.volume = volume;
    radio_eq_update();
    ts_init();
    fx_init();
    slide_init();
    xTaskCreate(radio_task, "radio", 2048, NULL, 4, NULL);
    /* FAAD2 place de gros tableaux sur la pile (SBR + PS : X_left/X_right ≈ 40 Kio, plus
     * l’hybride PS) : 96 Kio en DTCM (rapide, non accessible aux DMA) */
    static StackType_t audio_stack[24 * 1024] __attribute__((section(".dtcm")));
    static StaticTask_t audio_tcb __attribute__((section(".dtcm")));
    xTaskCreateStatic(audio_task, "audio", sizeof audio_stack / sizeof audio_stack[0], NULL, 5, audio_stack,
                      &audio_tcb);
}

void radio_get_status(radio_status_t *st)
{
    LOCK();
    *st = status;
    st->volume = volume;
    st->muted = muted;
    UNLOCK();
}

static void send(cmd_type_t t, uint16_t sid, bool reset)
{
    cmd_t c = {t, sid, reset};
    if (t == CMD_SCAN_CANCEL)
        scan_cancel = true;
    else if (status.state == RADIO_SCANNING)
        scan_cancel = true;      /* toute autre commande interrompt la recherche en cours */
    else if (t == CMD_SCAN)
        scan_cancel = false;
    xQueueSend(cmdq, &c, pdMS_TO_TICKS(100));
}

/* Autre chose va jouer : une extinction en douceur en cours n'a plus lieu d'être, le son revient */
static void ease_yield(void)
{
    taskENTER_CRITICAL();
    if (ease == EASE_DOWN || ease == EASE_HUSH || ease == EASE_STOPPING)
        ease = EASE_NONE;
    taskEXIT_CRITICAL();
}

void radio_play(uint16_t sid)
{
    ease_yield();
    replay_stop();
    send(CMD_PLAY, sid, false);
}

void radio_stop(void)
{
    /* après une descente : le silence tient jusqu'à l'arrêt fait (eased) ; sinon plus de fondu du tout */
    taskENTER_CRITICAL();
    if (ease == EASE_DOWN || ease == EASE_HUSH) {
        ease = EASE_STOPPING;
        ease_start = xTaskGetTickCount();
    } else if (ease != EASE_STOPPING) {
        ease = EASE_NONE;
    }
    taskEXIT_CRITICAL();
    tone_on = false;
    fx_reset();     /* un effet ne survit pas à l'extinction : la radio se rallume toujours normale */
    replay_off();
    stop_asked = true;
    send(CMD_STOP, 0, false);
}

void radio_eq_update(void)
{
    const settings_t *s = settings_get();
    eq_user_t u = {s->eq_preset, s->eq_bass, s->eq_treble, s->eq_loudness != 0};
    audio_out_eq(&u);
}

void radio_set_volume(uint8_t v)
{
    fade_ms = 0;
    volume = v > 100 ? 100 : v;
}

void radio_soft_start(uint16_t ms)
{
    taskENTER_CRITICAL();
    ease_ms = ms;
    ease_start = xTaskGetTickCount();
    ease = ms ? EASE_ARMED : EASE_NONE;
    taskEXIT_CRITICAL();
}

void radio_fade_out(uint16_t ms)
{
    taskENTER_CRITICAL();
    if (!ms) {
        if (ease == EASE_DOWN || ease == EASE_HUSH || ease == EASE_STOPPING)
            ease = EASE_NONE;
    } else if (ease == EASE_ARMED) {
        ease = EASE_HUSH;       /* allumée à l'instant, rien ne s'entend encore : le silence reste */
        ease_start = xTaskGetTickCount();
    } else if (ease != EASE_DOWN && ease != EASE_HUSH) {
        /* en pleine montée d'allumage, la descente part du niveau atteint, pas du volume entier */
        uint32_t now = xTaskGetTickCount(), up = now - ease_start, back = 0;
        if (ease == EASE_UP && ease_ms && up < ease_ms)
            back = (uint32_t)ms * (ease_ms - up) / ease_ms;
        ease_ms = ms;
        ease_start = now - back;
        ease = EASE_DOWN;
    }
    taskEXIT_CRITICAL();
}

void radio_fade_in(uint8_t v, uint16_t seconds)
{
    /* la montée d'un réveil : ni fondu d'allumage par-dessus, ni silence d'une extinction en cours */
    taskENTER_CRITICAL();
    ease = EASE_NONE;
    taskEXIT_CRITICAL();
    fade_target = v > 100 ? 100 : v;
    if (!seconds) {
        fade_ms = 0;
        volume = fade_target;
        return;
    }
    volume = 0;
    fade_start = xTaskGetTickCount();
    fade_ms = seconds * 1000u;
}

void radio_mute(bool m)
{
    muted = m;
}

void radio_pause(void)
{
    paused = true;
}

void radio_resume(void)
{
    paused = false;
}

/* Le retour au direct et les sauts déplacent le lecteur de la file différée et, effets en service, la
 * tête de la bande : c'est la tâche audio qui les fait, entre deux blocs de son. */
void radio_go_live(void)
{
    live_req = true;
}

void radio_seek(int32_t seconds)
{
    taskENTER_CRITICAL();
    seek_req += seconds;
    taskEXIT_CRITICAL();
}

void radio_scan_start(bool reset)
{
    ease_yield();
    send(CMD_SCAN, 0, reset);
}

void radio_scan_cancel(void)
{
    send(CMD_SCAN_CANCEL, 0, false);
}

void radio_sync_time(void)
{
    send(CMD_TIMESYNC, 0, false);
}

void radio_tone(bool on, uint8_t tone)
{
    if (on) {       /* une sonnerie : ni fondu d'allumage, ni silence d'une extinction en cours */
        taskENTER_CRITICAL();
        ease = EASE_NONE;
        taskEXIT_CRITICAL();
    }
    if (on && (!tone_on || tone != tone_id)) {
        tone_id = tone;
        tone_restart = true;
    }
    tone_on = on;
}

void radio_overlay(uint8_t tone, uint32_t ms, uint8_t volume)
{
    if (!ms) {
        ov_on = false;
        audio_out_overlay_flush();
        return;
    }
    audio_out_overlay_volume(volume);
    ov_tone = tone;
    ov_until = ms == RADIO_OVERLAY_FOREVER ? 0 : (xTaskGetTickCount() + pdMS_TO_TICKS(ms)) | 1;
    ov_restart = true;
    ov_on = true;
}

bool radio_tone_active(void)
{
    return ov_on || tone_on;
}

bool radio_get_slide(const uint16_t **pixels, uint16_t *w, uint16_t *h)
{
    return slide_get(pixels, w, h);
}
