#include "duoctl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "audio_out.h"
#include "bips.h"
#include "btlink.h"
#include "duo.h"
#include "log.h"
#include "platform.h"
#include "settings.h"
#include "spkprof.h"
#include "task.h"

#define SAVE_MS 2000u           /* les profils s'écrivent deux secondes après le dernier changement */

/* Mesure par les micros du module (duoctl.h) */
#define MIC_AMP_MS 8000u        /* ampli du poste tenu allumé le temps d'un essai, quel que soit le volume */
#define MIC_AMP_WAIT_MS 1500u   /* il met 0,3 s à démarrer */
#define MIC_PRET_MS 2000u       /* le module réveille son codec (0,5 s) puis dit « MIC PRET » */
#define MIC_WAKE_MS 450u        /* et jamais en moins de temps que cela */
#define MIC_RESULT_MS 4000u     /* après l'écoute : son analyse */
#define MIC_PAUSE_MS 300u       /* entre deux essais, dans le même silence : le module finit le sien */
#define MIC_LEAD_MS 250u        /* de « MIC PRET » au bip : la liaison, un tour de boucle */
#define MIC_TAIL_MS 140u        /* écoute : après l'arrivée la plus tardive du bip de l'enceinte, ses 20 ms et une marge */
/* Silence avant le bip. Le programme coupé, l'enceinte joue encore ce qui était parti vers elle : son retard.
 * Le bip ne part qu'une fois ce temps passé, plus cette marge de vrai silence : les micros entendent alors
 * chaque bip seul, celui du poste puis celui de l'enceinte. */
#define MIC_QUIET_MS 150u
#define MIC_MIN_MS 100u         /* l'enceinte ne peut pas jouer plus tôt que cela après le poste */
#define MIC_BEFORE_MS 120u      /* écoute courte : de 120 ms avant le retard connu */
#define MIC_AFTER_MS 180u       /* à 180 ms après */
#define MIC_LOCAL_TARGET (-300) /* force visée du bip du poste au micro, dixièmes de dB */
#define MIC_LOCAL_MIN (-600)
#define MIC_LOCAL_MAX (-120)
#define MIC_REMOTE_MIN (-500)
#define MIC_OVER_PROGRAM 60     /* bip du poste : 6 dB au plus au-dessus du gain où il joue le programme */
#define MIC_LOWER_LOUD 120      /* bip trop fort pour les micros : 12 dB de moins la fois suivante */
#define MIC_NET_FOUND 300       /* ressemblance d'un bip trouvé, en millièmes (esp32/main/ecoute.c) */
#define MIC_KEEP_STEP 4         /* un niveau n'est réécrit que s'il a bougé de 2 dB (pas de 0,5 dB) */
/* Mesure refaite parce que le son vers l'enceinte a été interrompu (« MIC REFAIRE » du module : sa liaison
 * Bluetooth a bloqué ; duoctl_disturbed() : il a manqué de son) : cinq secondes après la dernière
 * interruption, et jamais moins d'une minute après la mesure précédente (deux minutes jusqu'à la radio
 * 0.20.1 : poste du 29/12/2026, enceinte restée décalée après l'allumage du Wi-Fi, que rien n'a remesurée).
 * Une liaison qui coupe sans cesse ne doit pas faire taire le poste toutes les minutes : chaque mesure
 * refaite double cet espacement (deux minutes, quatre, huit… une demi-heure au plus), et il ne repart du plus
 * court qu'après un long calme, quatre fois l'espacement atteint. Une mesure d'office manquée (enceinte dans
 * une autre pièce : jamais entendue) arrête les suivantes. La connexion suivante de l'enceinte, ou un réglage
 * réussi à l'écran, remet tout à zéro. (Relecture du 28/12/2026 : une heure d'écoute, une interruption toutes
 * les 30 s, enceinte jamais entendue : 29 silences et 58 bips à fond.)
 * Seules les mesures refaites pour rien s'espacent ainsi : celle qui trouve le retard où il était, ou qui le
 * retrouve au contrôle, ou dont les contrôles ne tombent jamais d'accord (enceinte dont le retard bouge sans
 * cesse, ou mal entendue : mesurer plus souvent n'y changerait rien). Celle qui a servi (le retard avait changé,
 * un contrôle l'a confirmé) remet l'espacement au plus court, comme une mesure réussie demandée à l'écran : depuis le module 0.19.1 chaque trou de la liaison
 * est signalé, et une enceinte que chaque trou décale doit être remesurée après chacun, pas deux, quatre puis
 * huit minutes plus tard (poste du 01/01/2027 : « à chaque trou dans la transmission je constate une
 * désynchro »).
 * Une mesure d'office manquée n'arrête les suivantes que si l'enceinte n'a jamais été entendue depuis sa
 * connexion, ou après MIC_FAILS_MAX mesures manquées de suite. Sinon c'est une écoute manquée parmi d'autres
 * réussies (un bruit dans la pièce) : elle est refaite, après l'espacement, doublé. (Relecture du 01/01/2027 :
 * avec davantage de mesures, une seule écoute manquée sur vingt arrêtait tout en moins de deux heures.) Un
 * contrôle manqué est refait comme contrôle : sa série n'est pas oubliée, et si elle a servi l'espacement
 * revient au plus court. Un retard réglé à la main fait tomber la mesure à refaire. */
#define MIC_FAILS_MAX 3u
#define MIC_REDO_SETTLE_MS 5000u
#define MIC_REDO_EVERY_MS 60000u
#define MIC_REDO_MAX_MS 1920000u
#define MIC_REDO_CALM 4u
/* Contrôle. Une mesure d'office qui change le retard de plus de 10 ms est refaite trente secondes plus tard,
 * programme revenu : le retard d'une enceinte n'est pas le même quatre secondes après sa connexion, ou juste
 * après une interruption, que trente secondes plus tard (poste du 29/12/2026, JBL Flip 3 : 405 ms à la
 * connexion, 445 ms mesurés à la main 33 et 36 secondes après elle, à 0,1 ms près ; entre les deux, le poste
 * et elle ne jouaient plus ensemble ; sur le banc, le retard que la radio et le module y mettent ne bouge pas
 * de 3 ms entre 4 et 25 secondes). Trente secondes et non vingt : c'est le délai où elle était posée. La série s'arrête dès qu'un contrôle confirme la mesure
 * d'avant, ou retrouve le retard qui servait avant la série (ce qu'on avait mesuré entre-temps était
 * passager) ; trois contrôles au plus. Le profil de l'enceinte ne garde que le retard d'une série finie :
 * sinon il garderait le retard passager de la connexion, et la connexion suivante, le retrouvant, ne
 * contrôlerait plus rien. */
#define MIC_CHECK_MS 30000u
#define MIC_CHECK_MOVED_MS 10u
#define MIC_CHECKS 3
/* Mesure d'office coupée par le poste lui-même (pause, sourdine, station qui change, réveil, veille) : ce n'est
 * pas l'enceinte qui a manqué. Elle reprend quand le poste le peut de nouveau, deux fois au plus : avec un
 * silence de quelques secondes, on touche volontiers quelque chose à ce moment-là. */
#define MIC_RESUMES 2
/* L'enceinte qui vient de se relier ne reçoit rien d'autre que les bips tant que son retard n'est pas mesuré
 * (demande du 28/12/2026 : elle jouait d'abord trois secondes à côté du poste, puis se taisait pour la mesure).
 * Elle joue quand même, avec le retard gardé, dès que la mesure ne peut pas se faire bientôt : poste qui se
 * tait, réveil, station qui n'est pas à 48 kHz, mesure manquée ou abandonnée. Garde-fou : le poste a joué ce
 * temps-là sans elle depuis la connexion, en une fois ou par morceaux (des pauses qui se suivent repoussent
 * la mesure à chaque fois), elle joue. */
#define MIC_HOLD_MAX_MS 45000u
enum { M_IDLE, M_AMP, M_ASK, M_FLASH, M_PAUSE };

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
    uint16_t settled_ms;        /* celui que garde le profil : réglé à la main, ou mesuré par une série finie (MIC_CHECK_MS) */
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
    bool out_hold;              /* l'enceinte attend sa mesure : rien d'autre que les bips (audio_out_tap_hold) */
    /* mesure par les micros du module : menée par la tâche de liaison ; l'écran n'y dépose que des demandes */
    uint8_t m_state;
    bool m_pending;             /* à faire dès que le poste peut */
    bool m_asked;               /* demandée à l'écran : jusqu'à deux mesures d'accord */
    bool m_cancel;              /* abandon demandé à l'écran */
    bool m_wide;                /* écoute longue */
    bool m_capped_local;        /* le bip du poste a été retenu par le niveau du programme */
    bool m_muted;               /* le silence de la mesure est en place (audio_out_flash_mute) */
    bool m_redo;                /* la mesure en attente est demandée par le module (« MIC REFAIRE ») */
    bool m_again;               /* il l'a redemandée pendant une mesure : à refaire après elle */
    bool m_done;                /* une mesure a fini depuis le démarrage : m_done_t vaut */
    bool m_auto_off;            /* une mesure d'office a manqué : plus aucune jusqu'à la prochaine connexion */
    bool m_ok;                  /* une mesure a réussi depuis la connexion de l'enceinte */
    uint8_t m_fails;            /* mesures d'office manquées de suite depuis */
    bool m_retry;               /* la mesure en attente en refait une qui a manqué */
    uint8_t m_resumes;          /* reprises d'une mesure d'office coupée par le poste (MIC_RESUMES au plus) */
    bool m_first;               /* la première mesure de cette connexion reste à faire : l'enceinte se tait jusque-là */
    bool m_check;               /* la mesure en attente est un contrôle : à m_check_t, sans l'espacement des mesures refaites */
    uint8_t m_checks;           /* contrôles déjà demandés dans la série en cours */
    uint16_t m_base;            /* retard qui servait avant la série */
    uint32_t m_check_t;
    bool m_loud;                /* bip de l'enceinte pas entendu : le son de recours la tient éveillée à l'essai suivant */
    uint32_t hold_t;            /* dernier passage dans hold_update */
    uint32_t hold_ms;           /* temps, depuis la connexion, où le poste a joué pendant qu'elle attendait */
    uint32_t m_redo_every;      /* espacement des mesures refaites à la demande du module */
    bool m_moved;               /* réglage guidé : une mesure pas encore confirmée a été appliquée */
    uint16_t m_before;          /* et le retard d'avant, à remettre si le réglage n'aboutit pas */
    bool m_unsupported;         /* ce module ne connaît pas « MIC » */
    bool m_have_prev;
    bool m_heard;               /* le module a rendu sa réponse à l'écoute en cours */
    uint8_t m_tries;
    uint8_t bip;                /* niveau du bip gardé dans le profil de l'enceinte (SPKPROF_BIP) */
    uint16_t m_prev;            /* mesure précédente, pour l'accord */
    uint16_t m_max;             /* retard le plus long attendu à l'essai en cours */
    uint16_t m_rec;             /* durée de l'écoute demandée au module */
    int16_t m_local, m_remote;  /* niveaux des prochains bips */
    int16_t m_used_local, m_used_remote;    /* et ceux du bip en cours */
    uint32_t m_t;               /* entrée dans l'état */
    uint32_t m_can_t;           /* depuis quand le poste peut mesurer */
    uint32_t m_mute_t;          /* début du silence */
    uint32_t m_redo_t;          /* dernier « MIC REFAIRE » */
    uint32_t m_done_t;          /* fin de la dernière mesure */
    uint8_t mic, mic_why, mic_try;          /* pour l'écran */
    uint16_t mic_ms;
} d = {.out_mode = -1, .m_redo_every = MIC_REDO_EVERY_MS};

/* Niveau d'un bip et sa forme gardée : pas de 0,5 dB, 0 pour « jamais réglé » */
static uint8_t level_code(int16_t tenths)
{
    int c = (-tenths + 2) / 5;
    return (uint8_t)(c < 1 ? 1 : c > SPKPROF_BIP_MAX ? SPKPROF_BIP_MAX : c);
}

static int16_t code_level(uint8_t code, int16_t unset)
{
    return code ? (int16_t)(-5 * (int)code) : unset;
}

/* Appelée une fois, avant les tâches qui se servent de ce fichier : lire les profils prend le verrou du
 * stockage, ce qui ne doit jamais se faire sous section critique */
void duoctl_init(void)
{
    spkprof_init();
    d.delay_ms = d.settled_ms = duo_delay_ms(settings_get()->spk_delay);
    d.m_local = code_level(settings_get()->spk_mic & 0x7Fu, DUOCTL_MIC_LOCAL);
    d.m_remote = DUOCTL_MIC_REMOTE;
}

/* Réglages de l'enceinte dont l'adresse vient d'être apprise, ou ceux d'origine. Sous verrou. */
static void load(bool use)
{
    const spkprof_t *p = d.has_addr ? spkprof_find(d.addr, use) : NULL;
    d.delay_ms = d.settled_ms = duo_delay_ms(p ? p->delay : settings_get()->spk_delay);
    d.vol_local = p ? p->vol_local : d.has_addr ? DUOCTL_LOCAL_DEFAULT : 0;
    d.vol_remote = p ? p->vol_remote : 0;
    d.measured = p && SPKPROF_MEASURED(p);
    /* (le profil garde le niveau du bip de l'enceinte : il sert à savoir qu'elle a déjà été mesurée. Le bip,
     * lui, repart à fond à chaque connexion ; il n'est baissé que s'il sature les micros.) */
    d.bip = p ? SPKPROF_BIP(p) : 0;
    d.m_remote = DUOCTL_MIC_REMOTE;
    if (spkprof_dirty())
        d.changed_ms = platform_millis();
    d.seq++;
}

/* Le retard vient d'être réglé à la main (écran, page) : un contrôle en attente ne le déferait pas trente
 * secondes plus tard, et un contrôle en cours est abandonné (mic_tick), son résultat ne s'y substitue pas.
 * Sous verrou. */
static void check_drop(void)
{
    /* (ni mesure manquée à refaire : elle remplacerait ce qui vient d'être réglé) */
    if (d.m_retry && d.m_state == M_IDLE)
        d.m_pending = d.m_redo = d.m_retry = d.m_check = false;
    if (d.m_check && d.m_state == M_IDLE)
        d.m_pending = d.m_check = false;
    else if (d.m_check)
        d.m_cancel = true;
    d.m_checks = 0;
}

/* Garde les réglages en cours dans le profil de l'enceinte connue. Sous verrou. Le retard gardé est
 * `settled_ms` : pas celui d'une mesure qui attend son contrôle (MIC_CHECK_MS). */
static void keep(bool measured)
{
    d.measured = measured;
    if (d.has_addr) {
        spkprof_put(d.addr, duo_delay_store(d.settled_ms), d.vol_local, d.vol_remote, measured, d.bip);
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
    out->mic = d.m_pending && d.m_asked && d.m_state == M_IDLE ? DUOCTL_MIC_RUNNING : d.mic;
    out->mic_why = d.mic_why;
    out->mic_try = d.mic_try;
    out->mic_asked = d.m_asked;
    out->mic_auto = !(settings_get()->spk_mic & 0x80u);
    out->mic_ms = d.mic_ms;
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
    d.delay_ms = d.settled_ms = duo_delay_ms(duo_delay_store(ms));     /* par pas de 5 ms, borné */
    check_drop();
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

static void mic_fail(duoctl_why_t why, const char *what);
static void hold_update(void);

void duoctl_link(bool up)
{
    LOCK();
    d.peer = false;
    d.etat[0] = 0;
    d.m_unsupported = false;    /* le module a pu changer de version */
    UNLOCK();
    if (!up) {
        audio_out_bips(0, 0, 0, false);
        if (d.m_state != M_IDLE)
            mic_fail(DUOCTL_WHY_MODULE, "la liaison avec le module est tombée");
    }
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

/* ---------------------------------------------------------------- mesure par les micros du module */

/* Le poste peut-il mesurer maintenant ? Sinon, pourquoi. `*soon`, s'il est donné : l'obstacle est de ceux où
 * l'enceinte ne recevrait de toute façon pas de programme, et qui passent (rien ne joue encore, bips de la
 * page) ; une enceinte qui attend sa première mesure continue alors d'attendre. Sous verrou. */
static duoctl_why_t mic_cannot(bool *soon)
{
    const settings_t *s = settings_get();
    uint8_t floor = settings_volume_floor(s);
    bool wait = false;
    duoctl_why_t why =
        !d.spk ? DUOCTL_WHY_SPEAKER : !d.awake ? DUOCTL_WHY_STANDBY : d.ringing ? DUOCTL_WHY_RINGING
        : d.bips ? (wait = true, DUOCTL_WHY_BIPS) : d.m_unsupported ? DUOCTL_WHY_MODULE
        /* station qui n'est pas à 48 kHz : la mesure attend qu'on en change */
        : audio_out_rate() != 48000u ? DUOCTL_WHY_SOUND
        /* le poste se tait (réglage, volume à zéro ou sous le seuil de son ampli) : rien à accorder */
        : s->spk_duo == DUO_OFF || s->spk_duo >= DUO_MODES || !s->volume || s->volume < floor ? DUOCTL_WHY_SOUND
        /* rien ne joue encore (la station s'accroche : le fondu d'allumage tient le volume à zéro, radio.c),
         * pause ou sourdine : les bips, bornés par le niveau du programme, seraient muets. La mesure attend le
         * son, et part trois secondes après son retour, fondu fini. */
        : audio_out_tap_level() <= -900 || audio_out_local_level() <= -900 ? (wait = true, DUOCTL_WHY_SOUND)
        : DUOCTL_WHY_NONE;
    if (soon)
        *soon = wait;
    return why;
}

/* Fin de la mesure, quelle qu'elle soit : le silence est levé, le programme reprend */
static void mic_end(duoctl_mic_t result, duoctl_why_t why)
{
    /* Le module écoute encore, ou va analyser une écoute sans bip : qu'il n'en tire rien (il changerait
     * d'entrées pour rien, micro.h). Perdu si la file est pleine : sans gravité. */
    if ((d.m_state == M_ASK || d.m_state == M_FLASH) && !d.m_heard)
        btlink_send("MIC ANNULE");
    /* Réglage guidé qui n'aboutit pas : le retard d'une mesure non confirmée ne reste pas */
    if (d.m_moved && result != DUOCTL_MIC_OK) {
        LOCK();
        d.delay_ms = d.m_before;
        keep(d.measured);
        UNLOCK();
        LOG("bt", "synchro par les micros du module : retard remis à %u ms", (unsigned)d.m_before);
    }
    d.m_moved = false;
    if (d.m_loud) {
        d.m_loud = false;
        audio_out_hold_loud(false);
    }
    audio_out_flash_mute(false);
    d.m_muted = false;
    d.m_done = true;
    d.m_done_t = platform_millis();
    LOCK();
    bool asked = d.m_asked, redo = d.m_redo, was_check = d.m_check;
    unsigned checks = d.m_checks;
    if (result != DUOCTL_MIC_NONE)
        d.m_resumes = 0;        /* menée à son terme : le compte des reprises repart */
    d.m_state = M_IDLE;
    d.m_pending = d.m_asked = d.m_cancel = d.m_redo = d.m_check = d.m_retry = false;
    d.m_first = false;          /* faite, manquée ou abandonnée : l'enceinte n'attend plus (hold_update) */
    if (result != DUOCTL_MIC_OK)
        d.m_checks = 0;         /* (réussie : mic_ok décide de la suite de la série) */
    bool retry = false;
    if (result == DUOCTL_MIC_FAILED && !asked) {
        if (!d.m_ok || ++d.m_fails >= MIC_FAILS_MAX) {
            d.m_auto_off = true;    /* d'office et manquée : on n'insiste pas */
        } else {
            retry = true;           /* entendue jusqu'ici : refaite, plus tard */
            if (d.m_redo_every < MIC_REDO_MAX_MS)
                d.m_redo_every *= 2u;
        }
    } else if (result == DUOCTL_MIC_OK) {
        d.m_ok = true;
        d.m_fails = 0;
        if (asked) {
            d.m_auto_off = false;
            d.m_redo_every = MIC_REDO_EVERY_MS;
        } else if (redo && d.m_redo_every < MIC_REDO_MAX_MS) {
            d.m_redo_every *= 2u;
        }
    }
    /* Le module a signalé une interruption du son pendant cette mesure : elle ne vaut peut-être déjà plus.
     * (Ou elle a manqué, et sera refaite.) */
    if ((d.m_again || retry) && d.spk && !d.m_auto_off && !(settings_get()->spk_mic & 0x80u)) {
        d.m_pending = d.m_redo = d.m_wide = true;
        d.m_tries = 0;
        d.m_have_prev = false;
        d.m_redo_t = d.m_done_t;
        d.m_retry = retry;
        if (retry && was_check) {
            d.m_check = true;       /* (un contrôle manqué reste un contrôle, celui de la même série) */
            d.m_checks = (uint8_t)checks;
            d.m_check_t = d.m_done_t;
        }
    }
    d.m_again = false;
    d.mic = (uint8_t)result;
    d.mic_why = (uint8_t)why;
    d.seq++;
    UNLOCK();
}

static void mic_fail(duoctl_why_t why, const char *what)
{
    (void)what;
    LOGW("bt", "synchro par les micros du module : manquée après %u essai(s), %s", (unsigned)d.m_tries, what);
    mic_end(DUOCTL_MIC_FAILED, why);
}

/* Un essai commence : l'ampli du poste allumé quel que soit le volume, et le silence, s'il n'est pas déjà en
 * place (les essais d'une même mesure se suivent sans que le programme revienne). L'enceinte y est tenue
 * éveillée par un son que l'on n'entend pas (audio_out.h). */
static void mic_begin(uint32_t now)
{
    audio_out_amp_need(MIC_AMP_MS);
    /* (la sortie audio a pu lever le silence d'elle-même entre deux essais : au bout de trente secondes, ou
     * parce que la fréquence du son a changé ; il est alors redemandé, et son attente repart) */
    if (!d.m_muted || !audio_out_flash_muted()) {
        if (!audio_out_flash_mute(true)) {
            d.m_tries++;
            mic_fail(DUOCTL_WHY_SOUND, "la station écoutée n'est pas à 48 kHz");
            return;
        }
        d.m_muted = true;
        d.m_mute_t = now;
    }
    /* où attendre le bip de l'enceinte après celui du poste */
    unsigned expect = d.m_have_prev ? d.m_prev : d.delay_ms, max = DUO_DELAY_MAX_MS;
    if (!d.m_wide)
        max = expect + MIC_AFTER_MS > DUO_DELAY_MAX_MS ? DUO_DELAY_MAX_MS : expect + MIC_AFTER_MS;
    d.m_max = (uint16_t)max;
    LOCK();
    d.m_state = M_AMP;
    d.m_t = now;
    d.mic = DUOCTL_MIC_RUNNING;
    d.mic_try = (uint8_t)(d.m_tries + 1u);
    d.seq++;
    UNLOCK();
}

/* Le silence a-t-il assez duré pour demander l'écoute ? Le module répond « MIC PRET » MIC_WAKE_MS plus tard
 * au plus tôt, et le bip part à ce moment-là : l'enceinte doit alors avoir fini de jouer le programme d'avant
 * (son retard, le plus long attendu), et s'être tue MIC_QUIET_MS. */
static bool mic_quiet(uint32_t now)
{
    uint32_t need = (uint32_t)d.m_max + MIC_QUIET_MS;
    return now - d.m_mute_t + MIC_WAKE_MS >= need;
}

/* Demande l'écoute au module ; le bip part à son « MIC PRET » */
static void mic_ask(uint32_t now)
{
    char m[44];
    unsigned expect = d.m_have_prev ? d.m_prev : d.delay_ms, min = MIC_MIN_MS, max = d.m_max;
    if (!d.m_wide)
        min = expect > MIC_BEFORE_MS + MIC_MIN_MS ? expect - MIC_BEFORE_MS : MIC_MIN_MS;
    d.m_rec = (uint16_t)(MIC_LEAD_MS + max + BIPS_FLASH_MS + MIC_TAIL_MS);
    snprintf(m, sizeof m, "MIC ECOUTE %u %u %u %u", (unsigned)d.m_rec, min, max, (unsigned)BIPS_FLASH_MS);
    if (!btlink_send(m))
        return;                 /* file de la liaison pleine : au tour suivant */
    d.m_state = M_ASK;
    d.m_heard = false;
    d.m_t = now;
    LOG("bt", "synchro par les micros du module : essai %u, silence depuis %lu ms, bip de l'enceinte attendu de %u à %u ms "
        "après celui du poste", (unsigned)d.m_tries + 1u, (unsigned long)(now - d.m_mute_t), min, max);
}

/* « MIC PRET » : le module enregistre. Le bip part : celui de l'enceinte à fond, celui du poste à son niveau. */
static void mic_fire(void)
{
    /* Le bip de l'enceinte : son plein niveau, où que soit le volume d'écoute (le module a déjà mis son volume
     * propre au maximum, bt.c). Il n'est plus bas que s'il a saturé les micros à l'essai d'avant. Celui du
     * poste, que les micros entendent de tout près : jamais beaucoup plus fort que le programme. */
    int r = d.m_remote, l = d.m_local;
    if (r < -900)
        r = -900;
    int capl = audio_out_local_level() + MIC_OVER_PROGRAM;
    if (capl > cap_local())
        capl = cap_local();
    d.m_capped_local = l > capl;
    if (l > capl)
        l = capl;
    if (l < -900)
        l = -900;
    d.m_used_local = (int16_t)l;
    d.m_used_remote = (int16_t)r;
    if (!audio_out_flash_fire((int16_t)l, (int16_t)r)) {
        d.m_tries++;
        mic_fail(DUOCTL_WHY_SOUND, "la sortie audio a refusé le bip");      /* (en M_ASK : « MIC ANNULE » part) */
        return;
    }
    d.m_state = M_FLASH;
    d.m_t = platform_millis();
}

static int16_t clamp_local(int l)
{
    return (int16_t)(l > MIC_LOCAL_MAX ? MIC_LOCAL_MAX : l < MIC_LOCAL_MIN ? MIC_LOCAL_MIN : l);
}

static int16_t clamp_remote(int r)
{
    return (int16_t)(r > 0 ? 0 : r < MIC_REMOTE_MIN ? MIC_REMOTE_MIN : r);
}

/* Niveaux des bips de la fois suivante, d'après ce que le module a entendu de ceux-ci. `loud` : bip trop fort
 * pour les micros, 1 le poste, 2 l'enceinte. Celui du poste se règle pour arriver à -30 dB aux micros ; retenu
 * par le volume d'écoute, il n'est jamais monté : il ne jouerait pas plus fort. Celui de l'enceinte reste à
 * fond, sauf s'il sature. */
static void mic_levels(int lvl_local, int net_local, unsigned loud)
{
    if (loud & 1u) {
        d.m_local = clamp_local(d.m_used_local - MIC_LOWER_LOUD);
    } else if (net_local >= MIC_NET_FOUND) {
        int dl = (MIC_LOCAL_TARGET - lvl_local) / 2;
        dl = dl > 60 ? 60 : dl < -60 ? -60 : dl;
        if (d.m_capped_local && dl > 0)
            dl = 0;
        d.m_local = clamp_local((d.m_capped_local ? d.m_used_local : d.m_local) + dl);
    }
    if (loud & 2u)
        d.m_remote = clamp_remote(d.m_used_remote - MIC_LOWER_LOUD);
}

static void mic_levels_keep(void)
{
    settings_t *s = settings_get();
    uint8_t c = level_code(d.m_local);
    bool save = false;
    LOCK();                     /* (l'écran change le bit voisin : duoctl_mic_auto) */
    uint8_t was = s->spk_mic & 0x7Fu;
    if (!was || c > was + MIC_KEEP_STEP - 1 || was > c + MIC_KEEP_STEP - 1) {
        s->spk_mic = (uint8_t)((s->spk_mic & 0x80u) | c);
        save = true;
    }
    UNLOCK();
    if (save)
        settings_save();
    c = level_code(d.m_remote);
    LOCK();
    if (d.has_addr && (!d.bip || c > d.bip + MIC_KEEP_STEP - 1 || d.bip > c + MIC_KEEP_STEP - 1)) {
        d.bip = c;
        keep(d.measured);
    }
    UNLOCK();
}

/* Un essai n'a pas abouti : un autre après une pause, écoute longue, s'il en reste */
static void mic_again(duoctl_why_t why, const char *what, bool retry)
{
    uint8_t max = d.m_asked ? DUOCTL_MIC_TRIES_ASKED : DUOCTL_MIC_TRIES;
    d.m_tries++;
    mic_levels_keep();
    if (!retry || d.m_tries >= max) {
        mic_fail(why, what);
        return;
    }
    LOG("bt", "synchro par les micros du module : essai %u manqué, %s ; prochains bips à %d et %d dixièmes de dB%s",
        (unsigned)d.m_tries, what, d.m_local, d.m_remote, d.m_loud ? ", enceinte tenue éveillée par le son grave qui s'entend" : "");
    /* L'enceinte dormait peut-être, malgré le son qu'on n'entend pas : celui qui s'entend dès maintenant, pour
     * qu'elle soit éveillée au bip suivant */
    audio_out_hold_loud(d.m_loud);
    d.m_wide = true;            /* dans le même silence : le programme ne revient pas entre deux essais */
    d.m_state = M_PAUSE;
    d.m_t = platform_millis();
}

/* Le retard trouvé part tout de suite vers la sortie audio, pendant que tout se tait encore : le changer
 * une fois le programme revenu s'entendrait dans le poste */
static void mic_apply_delay(void)
{
    uint8_t set = settings_get()->spk_duo;
    duo_mode_t mode = d.spk && set < DUO_MODES ? (duo_mode_t)set : DUO_OFF;
    audio_out_duo(mode, d.delay_ms);
    d.out_mode = (int8_t)mode;
    d.out_delay = d.delay_ms;
}

static void mic_ok(long tenths, int lvl_local, int lvl_remote, int net_local, int net_remote, int noise, unsigned loud)
{
    unsigned ms = (unsigned)((tenths + 5) / 10);
    (void)lvl_remote, (void)net_remote, (void)noise;    /* (pour le journal) */
    mic_levels(lvl_local, net_local, loud);
    if (tenths < (long)MIC_MIN_MS * 10 || ms > DUO_DELAY_MAX_MS) {
        mic_again(DUOCTL_WHY_REMOTE, "retard hors de ce que le poste sait rattraper", true);
        return;
    }
    LOG("bt", "synchro par les micros du module : enceinte %u ms après le poste ; bips joués à %d et %d dixièmes de dB, "
        "entendus à %d (net %d) et %d (net %d), fond %d%s", ms, d.m_used_local, d.m_used_remote, lvl_local, net_local, lvl_remote,
        net_remote, noise, loud ? ", trop forts pour les micros : baissés" : "");
    /* Demandée à l'écran : deux mesures de suite doivent tomber d'accord. En attendant, celle-ci sert déjà. */
    bool agree = d.m_have_prev && (ms > d.m_prev ? ms - d.m_prev : d.m_prev - ms) <= DUOCTL_MIC_AGREE_MS;
    if (d.m_asked && !agree) {
        LOCK();
        d.m_moved = true;
        d.delay_ms = (uint16_t)ms;
        d.m_prev = (uint16_t)ms;
        d.m_have_prev = true;
        d.seq++;
        UNLOCK();
        d.m_tries++;
        mic_levels_keep();
        if (d.m_tries >= DUOCTL_MIC_TRIES_ASKED) {
            mic_fail(DUOCTL_WHY_UNSTABLE, "le retard de l'enceinte change d'une mesure à l'autre");
            return;
        }
        mic_apply_delay();
        d.m_wide = false;       /* la suivante autour de celle-ci, dans le même silence */
        d.m_state = M_PAUSE;
        d.m_t = platform_millis();
        return;
    }
    d.m_tries++;
    mic_levels_keep();
    LOCK();
    unsigned was = d.delay_ms;
    bool asked = d.m_asked;
    if (asked)
        ms = (ms + d.m_prev + 1u) / 2u;
    /* Faut-il un contrôle (MIC_CHECK_MS) ? Oui si cette mesure d'office a changé le retard, sauf si c'est pour
     * retrouver celui d'avant la série. */
    if (!d.m_checks)
        d.m_base = (uint16_t)was;
    unsigned moved = ms > was ? ms - was : was - ms, off = ms > d.m_base ? ms - d.m_base : d.m_base - ms;
    bool back = d.m_checks && off <= MIC_CHECK_MOVED_MS;
    bool check = !asked && !(settings_get()->spk_mic & 0x80u) && moved > MIC_CHECK_MOVED_MS && !back && d.m_checks < MIC_CHECKS;
    d.delay_ms = (uint16_t)ms;  /* à la milliseconde, pour cette connexion ; le profil le garde par pas de 5 ms */
    d.mic_ms = (uint16_t)ms;
    if (!check) {
        d.settled_ms = (uint16_t)ms;
        keep(d.measured);
    }
    UNLOCK();
    /* (une seule ligne, et courte : chaque ligne retient la tâche de liaison une dizaine de millisecondes, et il
     * s'en écrit déjà quatre à cet instant ; btlink.c, adv_poll) */
    LOG("bt", "poste et enceinte, synchronisés par les micros du module : poste retardé de %u ms (%u avant)%s", ms, was,
        check ? ", à contrôler dans 30 s" : d.m_checks ? back ? ", retard d'avant retrouvé : gardé" : ", contrôle fait : gardé" : "");
    (void)was;
    mic_apply_delay();
    mic_end(DUOCTL_MIC_OK, DUOCTL_WHY_NONE);
    if (!check) {
        /* fin d'une série : le retard n'est pas revenu où il était, et ce contrôle confirme la mesure d'avant.
         * Elle a servi, les mesures refaites repartent de l'espacement le plus court (MIC_REDO_EVERY_MS) */
        if (d.m_checks && !back && moved <= MIC_CHECK_MOVED_MS)
            d.m_redo_every = MIC_REDO_EVERY_MS;
        d.m_checks = 0;
        return;
    }
    uint32_t now = platform_millis();
    LOCK();
    bool go = d.spk && !d.m_auto_off && !d.m_asked;
    if (go) {
        /* (une interruption signalée pendant la mesure a fait redemander une mesure par mic_end : le contrôle en
         * tient lieu, écoute longue ; sinon il écoute autour de cette mesure) */
        d.m_checks++;
        d.m_wide = d.m_redo;
        d.m_pending = d.m_check = true;
        d.m_redo = false;
        d.m_tries = 0;
        d.m_have_prev = false;
        d.m_check_t = now + MIC_CHECK_MS;
    } else {
        d.m_checks = 0;
    }
    UNLOCK();
}

static void mic_err(const char *a)
{
    char word[12] = "";
    int lvl_local = 0, net_local = 0, net_remote = 0;
    unsigned loud = 0;
    sscanf(a, "%11s %d %d %d %u", word, &lvl_local, &net_local, &net_remote, &loud);
    if (!strcmp(word, "ENCEINTE")) {
        mic_levels(lvl_local, net_local, loud);
        if (loud & 2u) {
            /* trop fort : pas reconnu (mic_levels l'a baissé) */
            mic_again(DUOCTL_WHY_LOUD, "bip de l'enceinte trop fort pour les micros", true);
            return;
        }
        /* baissé plus tôt parce qu'il saturait : remonté */
        d.m_remote = clamp_remote(d.m_remote + 60);
        d.m_loud = true;
        mic_again(DUOCTL_WHY_REMOTE, "bip de l'enceinte pas entendu", true);
    } else if (!strcmp(word, "POSTE")) {
        /* monté, s'il ne l'a pas été par le volume d'écoute ; trop fort, baissé */
        if (loud & 1u)
            d.m_local = clamp_local(d.m_used_local - MIC_LOWER_LOUD);
        else if (!d.m_capped_local)
            d.m_local = clamp_local(d.m_local + 60);
        mic_again(DUOCTL_WHY_LOCAL, "bip du poste pas entendu", true);
    } else if (!strcmp(word, "MUET")) {
        /* rien du tout : un bip plus fort n'y ferait rien */
        mic_again(DUOCTL_WHY_LOCAL, "les micros n'ont rien donné", true);
    } else if (!strcmp(word, "OCCUPE") || !strcmp(word, "TROU")) {
        mic_again(DUOCTL_WHY_MODULE, word[0] == 'O' ? "le module écoutait déjà" : "du son a été perdu pendant l'écoute", true);
    } else if (!strcmp(word, "MEMOIRE")) {
        mic_again(DUOCTL_WHY_BUSY, "le module manque de mémoire en ce moment", false);
    } else {
        mic_again(!strcmp(word, "CODEC") ? DUOCTL_WHY_CODEC : DUOCTL_WHY_MODULE,
                  !strcmp(word, "CODEC") ? "le codec du module ne répond pas" : !strcmp(word, "MEMOIRE") ? "le module manque de mémoire"
                  : "le module a refusé la demande", false);
    }
}

/* Le son vers l'enceinte a été interrompu `ms` millisecondes : son retard est à mesurer de nouveau, une fois le
 * son revenu pour de bon (MIC_REDO_SETTLE_MS) et pas trop souvent (m_redo_every) */
static void mic_redo(unsigned long ms, const char *what)
{
    uint32_t now = platform_millis();
    bool take, first;
    LOCK();
    bool autom = !(settings_get()->spk_mic & 0x80u);
    take = d.spk && autom && !d.m_asked && !d.m_auto_off;
    first = take && !d.m_redo && !d.m_again;
    if (take && d.m_state == M_IDLE && d.m_pending && d.m_first) {
        /* La première mesure de cette connexion reste à faire, et l'enceinte l'attend en silence : elle ne
         * devient pas une mesure « refaite », espacée de la précédente. Elle laisse seulement le son se poser. */
        d.m_wide = true;
        d.m_can_t = now;
        first = false;
    } else if (take && d.m_state == M_IDLE && d.m_pending && d.m_check) {
        /* Un contrôle attend déjà : il en tiendra lieu, une fois le son revenu pour de bon */
        if ((int32_t)(d.m_check_t - (now + MIC_REDO_SETTLE_MS)) < 0)
            d.m_check_t = now + MIC_REDO_SETTLE_MS;
        d.m_wide = true;
        first = false;
    } else if (take && d.m_state == M_IDLE) {
        if (!d.m_pending) {
            d.m_tries = 0;
            d.m_have_prev = false;
            d.m_wide = true;        /* il a pu changer de beaucoup */
            /* (après un long calme, l'espacement repart du plus court) */
            if (d.m_done && now - d.m_done_t >= MIC_REDO_CALM * d.m_redo_every)
                d.m_redo_every = MIC_REDO_EVERY_MS;
        }
        d.m_pending = d.m_redo = true;
        d.m_retry = false;      /* (c'est une interruption qui la demande à présent) */
        d.m_redo_t = now;
    } else if (take) {
        d.m_again = true;
    }
    UNLOCK();
    /* (dit une fois par mesure à refaire : une liaison qui bloque sans cesse ne remplit pas le journal) */
    if (first)
        LOG("bt", "le son vers l'enceinte a été interrompu %lu ms (%s) : son retard sera mesuré de nouveau", ms, what);
    (void)ms, (void)what;       /* (pour le journal) */
}

void duoctl_disturbed(uint32_t ms, const char *what)
{
    mic_redo(ms, what);
    hold_update();
}

/* Message « MIC … » du module */
static void mic_event(const char *a)
{
    long t;
    int v[5];
    unsigned loud = 0;
    if (!strncmp(a, "PRET", 4) && (!a[4] || a[4] == ' ')) {
        if (d.m_state != M_ASK)
            return;
        /* Le module dit la durée du bip qu'il va chercher. Un module d'avant la version 0.19.0 ne dit rien, et
         * cherche un bip de 80 ms : il ne reconnaîtrait pas celui-ci. */
        if (strtoul(a + 4, NULL, 10) != BIPS_FLASH_MS) {
            d.m_unsupported = true;
            d.m_tries++;
            mic_fail(DUOCTL_WHY_MODULE, "ce module attend un bip d'une autre durée (version antérieure à " DUOCTL_MIC_MODULE_MIN ")");
            return;
        }
        mic_fire();
    } else if (!strncmp(a, "REFAIRE", 7)) {
        /* Le son vers l'enceinte a été interrompu (liaison Bluetooth bloquée, téléphone qui se relie) : elle a
         * vidé puis refait son avance, et son retard n'est sans doute plus celui qui a été mesuré */
        mic_redo(strtoul(a + 7, NULL, 10), "liaison Bluetooth");
    } else if (sscanf(a, "OK %ld %d %d %d %d %d %u", &t, &v[0], &v[1], &v[2], &v[3], &v[4], &loud) >= 6) {
        if (d.m_state == M_FLASH) {
            d.m_heard = true;
            mic_ok(t, v[0], v[1], v[2], v[3], v[4], loud);
        }
    } else if (!strncmp(a, "ERR ", 4)) {
        if (d.m_state == M_ASK || d.m_state == M_FLASH) {
            d.m_heard = true;
            mic_err(a + 4);
        }
    }
}

/* À chaque tour de la tâche de liaison */
static void mic_tick(void)
{
    uint32_t now = platform_millis();
    LOCK();
    duoctl_why_t no = mic_cannot(NULL);
    bool cancel = d.m_cancel, pending = d.m_pending;
    d.m_cancel = false;
    UNLOCK();
    if (no)
        d.m_can_t = now;
    if (d.m_state != M_IDLE && (no || cancel)) {
        /* l'enceinte s'en va, un réveil sonne, le poste passe en veille, ou on a renoncé à l'écran */
        if (no == DUOCTL_WHY_SPEAKER || cancel) {
            mic_end(DUOCTL_MIC_NONE, DUOCTL_WHY_NONE);
        } else if (!d.m_asked && no != DUOCTL_WHY_MODULE && d.m_resumes < MIC_RESUMES) {
            /* d'office, et c'est le poste qui l'a coupée : le silence est levé, elle reste à faire, et repart
             * trois secondes après que le poste le peut de nouveau (plus haut, MIC_RESUMES) */
            d.m_resumes++;
            LOG("bt", "synchro par les micros du module : coupée par le poste, reprise dès qu'il le pourra (%u sur %u)",
                (unsigned)d.m_resumes, (unsigned)MIC_RESUMES);
            bool first = d.m_first, check = d.m_check;
            uint8_t checks = d.m_checks;
            mic_end(DUOCTL_MIC_NONE, DUOCTL_WHY_NONE);
            LOCK();
            d.m_pending = true;
            d.m_first = first;      /* c'était la première de la connexion : l'enceinte l'attend toujours */
            d.m_check = check;      /* ou un contrôle : il le reste, sa série aussi */
            d.m_checks = checks;
            if (check)
                d.m_redo = false;
            /* (et si le module a signalé une interruption pendant elle, mic_end vient d'en faire une mesure
             * « refaite », espacée de deux minutes : pas celle que l'enceinte attend en silence) */
            if (first)
                d.m_redo = false;
            d.m_tries = 0;
            d.m_have_prev = false;
            UNLOCK();
        } else {
            mic_fail(no, "le poste ne peut plus mesurer");
        }
        return;
    }
    switch (d.m_state) {
    case M_IDLE:
        /* (rien tant que le poste ne peut pas : la mesure attend, et le délai de pose repart ensuite) */
        if (pending && (cancel || no == DUOCTL_WHY_SPEAKER))
            mic_end(DUOCTL_MIC_NONE, DUOCTL_WHY_NONE);
        else if (pending && !no && now - d.m_can_t >= DUOCTL_MIC_SETTLE_MS &&
                 /* contrôle : à son heure */
                 (!d.m_check || (int32_t)(now - d.m_check_t) >= 0) &&
                 /* refaite après une interruption : une fois le son revenu pour de bon, et pas trop souvent */
                 (!d.m_redo || (now - d.m_redo_t >= MIC_REDO_SETTLE_MS && (!d.m_done || now - d.m_done_t >= d.m_redo_every))))
            mic_begin(now);
        break;
    case M_AMP:
        if (audio_out_amp_ready()) {
            if (mic_quiet(now))
                mic_ask(now);
        } else if (now - d.m_t >= MIC_AMP_WAIT_MS) {
            mic_again(DUOCTL_WHY_SOUND, "l'ampli du poste ne démarre pas", false);
        }
        break;
    case M_ASK:
        if (now - d.m_t >= MIC_PRET_MS)
            mic_again(DUOCTL_WHY_MODULE, "le module ne répond pas", false);
        break;
    case M_FLASH:
        if (now - d.m_t >= d.m_rec + MIC_RESULT_MS)
            mic_again(DUOCTL_WHY_MODULE, "le module n'a pas rendu sa mesure", false);
        break;
    case M_PAUSE:
        if (now - d.m_t >= MIC_PAUSE_MS)
            mic_begin(now);
        break;
    }
}

/* L'enceinte attend-elle sa première mesure en silence ? Appliqué à la sortie audio : elle n'en reçoit plus que
 * les bips. Tâche de liaison, à chaque tour et après chaque message « MIC ». */
static void hold_update(void)
{
    uint32_t now = platform_millis();
    bool soon = false, late = false;
    LOCK();
    duoctl_why_t no = mic_cannot(&soon);
    bool hold = d.spk && d.m_first && (d.m_pending || d.m_state != M_IDLE) && (!no || soon);
    /* (le garde-fou ne compte que le temps où le poste, lui, joue : une pause peut durer) */
    if (hold && !no) {
        d.hold_ms += now - d.hold_t;
        if (d.hold_ms >= MIC_HOLD_MAX_MS) {
            d.m_first = false;
            hold = false;
            late = true;
        }
    }
    d.hold_t = now;
    UNLOCK();
    if (late)
        LOGW("bt", "enceinte : le poste a joué %u s sans elle et sa mesure n'est pas faite, le son lui est rendu", (unsigned)(MIC_HOLD_MAX_MS / 1000u));
    if (hold != d.out_hold) {
        d.out_hold = hold;
        audio_out_tap_hold(hold);
        LOG("bt", "enceinte : %s", hold ? "rien d'autre que les bips tant que son retard n'est pas mesuré" : "le son lui est rendu");
    }
}

duoctl_why_t duoctl_mic_start(void)
{
    LOCK();
    duoctl_why_t why = mic_cannot(NULL);
    if (!why) {
        d.m_asked = d.m_pending = true;
        d.m_cancel = false;
        d.m_redo = d.m_again = d.m_retry = false;   /* (demandée à l'écran : ni l'attente ni l'espacement des mesures refaites d'office) */
        d.m_check = false;              /* (ni contrôle : ses deux mesures d'accord en tiennent lieu) */
        d.m_checks = 0;
        if (!d.m_moved)
            d.m_before = d.delay_ms;
        if (d.m_state == M_IDLE) {      /* (sinon celle de la connexion est en cours : elle devient celle-ci) */
            d.m_tries = 0;
            d.m_have_prev = false;
            d.m_wide = true;
            d.mic = DUOCTL_MIC_RUNNING;
            d.mic_try = 1;
        }
        d.seq++;
    }
    UNLOCK();
    return why;
}

void duoctl_mic_cancel(void)
{
    LOCK();
    d.m_cancel = true;
    UNLOCK();
}

void duoctl_mic_auto(bool on)
{
    LOCK();
    settings_t *s = settings_get();
    s->spk_mic = (uint8_t)((s->spk_mic & 0x7Fu) | (on ? 0u : 0x80u));
    if (!on && !d.m_asked && d.m_state == M_IDLE) {
        check_drop();
        d.m_pending = d.m_first = false;
    }
    d.seq++;
    UNLOCK();
    settings_save();
}

bool duoctl_event(const char *m)
{
    if (!strncmp(m, "MIC ", 4)) {
        mic_event(m + 4);
        hold_update();          /* mesure finie : le son revient à l'enceinte sans attendre le tour suivant */
        return true;
    }
    /* un module d'avant la version 0.18.0 ne connaît pas « MIC ECOUTE » : on ne le lui redemande pas */
    if (d.m_state == M_ASK && !strcmp(m, "ERR commande inconnue")) {
        d.m_unsupported = true;
        d.m_heard = true;       /* (il ne comprendrait pas davantage « MIC ANNULE ») */
        d.m_tries++;
        mic_fail(DUOCTL_WHY_MODULE, "ce module ne sait pas écouter (version antérieure à " DUOCTL_MIC_MODULE_MIN ")");
        return false;
    }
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
            d.delay_ms = d.settled_ms = duo_delay_ms(duo_delay_store((uint16_t)v[0]));
            check_drop();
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
    /* L'enceinte vient de se relier : son retard n'est plus celui de la dernière fois. Il sera mesuré par les
     * micros du module dès que le poste le peut (mic_tick), écoute courte si elle l'a déjà été. */
    if (speaker_on && !was_on) {
        d.m_pending = !(settings_get()->spk_mic & 0x80u);
        d.m_first = d.m_pending;        /* d'ici là, elle ne joue que les bips (hold_update) */
        d.hold_ms = 0;
        d.m_asked = d.m_cancel = d.m_have_prev = d.m_redo = d.m_again = d.m_auto_off = d.m_ok = d.m_retry = false;
        d.m_fails = 0;
        d.m_redo_every = MIC_REDO_EVERY_MS;
        d.m_resumes = 0;
        d.m_tries = 0;
        d.m_wide = !d.measured && !d.bip;
        d.m_can_t = platform_millis();
        d.mic = DUOCTL_MIC_NONE;
        d.mic_why = DUOCTL_WHY_NONE;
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
    mic_tick();
    hold_update();
}
