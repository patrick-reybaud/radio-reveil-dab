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

/* Mesure par les micros du module (duoctl.h) */
#define MIC_AMP_MS 8000u        /* ampli du poste tenu allumé le temps de la mesure, quel que soit le volume */
#define MIC_AMP_WAIT_MS 1500u   /* il met 0,3 s à démarrer */
#define MIC_PRET_MS 2000u       /* le module réveille son codec (0,3 s) puis dit « MIC PRET » */
#define MIC_RESULT_MS 4000u     /* après l'écoute : son analyse */
#define MIC_PAUSE_MS 1500u      /* entre deux essais : le programme reprend */
#define MIC_LEAD_MS 250u        /* de « MIC PRET » au bip : la liaison, un tour de boucle, 30 ms de coupure */
#define MIC_GAP_MS 30u
#define MIC_TAIL_MS 140u        /* écoute : après l'arrivée la plus tardive du bip de l'enceinte, ses 80 ms et une marge */
/* Coupure du programme. Il ne revient dans chacun qu'après son retard : dans l'enceinte après le sien, dans le
 * poste après celui qu'on lui donne. Il suffit donc de couper le temps que le bip de l'enceinte passe, au-delà
 * de ce retard-là : ses 80 ms, une marge, et ce qu'elle peut avoir de plus que le poste. Pour une enceinte
 * connue, un tiers de seconde. */
#define MIC_CUT_MS 140u
#define MIC_CUT_MIN_MS 200u
#define MIC_MIN_MS 100u         /* l'enceinte ne peut pas jouer plus tôt que cela après le poste */
#define MIC_BEFORE_MS 120u      /* écoute courte : de 120 ms avant le retard connu */
#define MIC_AFTER_MS 180u       /* à 180 ms après */
#define MIC_LOCAL_TARGET (-300) /* force visée du bip du poste au micro, dixièmes de dB */
#define MIC_LOCAL_MIN (-600)
#define MIC_LOCAL_MAX (-120)
#define MIC_REMOTE_MIN (-500)
#define MIC_OVER_PROGRAM 60     /* chaque bip : 6 dB au plus au-dessus du gain où son côté joue le programme */
#define MIC_LOWER_LOUD 120      /* bip trop fort pour les micros : 12 dB de moins la fois suivante */
#define MIC_NET_FOUND 300       /* ressemblance d'un bip trouvé, en millièmes (esp32/main/ecoute.c) */
#define MIC_NET_LOW 550         /* en dessous, le bip de l'enceinte est monté pour la fois suivante */
#define MIC_NET_HIGH 800        /* au-dessus, et 25 dB au-dessus du bruit de fond, il est baissé */
#define MIC_KEEP_STEP 4         /* un niveau n'est réécrit que s'il a bougé de 2 dB (pas de 0,5 dB) */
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
    /* mesure par les micros du module : menée par la tâche de liaison ; l'écran n'y dépose que des demandes */
    uint8_t m_state;
    bool m_pending;             /* à faire dès que le poste peut */
    bool m_asked;               /* demandée à l'écran : jusqu'à deux mesures d'accord */
    bool m_cancel;              /* abandon demandé à l'écran */
    bool m_wide;                /* écoute longue */
    bool m_capped;              /* le bip de l'enceinte a été retenu par le niveau du programme */
    bool m_capped_local;        /* et celui du poste */
    bool m_moved;               /* réglage guidé : une mesure pas encore confirmée a été appliquée */
    uint16_t m_before;          /* et le retard d'avant, à remettre si le réglage n'aboutit pas */
    bool m_unsupported;         /* ce module ne connaît pas « MIC » */
    bool m_have_prev;
    bool m_heard;               /* le module a rendu sa réponse à l'écoute en cours */
    uint8_t m_tries;
    uint8_t bip;                /* niveau du bip gardé dans le profil de l'enceinte (SPKPROF_BIP) */
    uint16_t m_prev;            /* mesure précédente, pour l'accord */
    uint16_t m_listen;          /* coupure du programme après le bip */
    uint16_t m_rec;             /* durée de l'écoute demandée au module */
    int16_t m_local, m_remote;  /* niveaux des prochains bips */
    int16_t m_used_local, m_used_remote;    /* et ceux du bip en cours */
    uint32_t m_t;               /* entrée dans l'état */
    uint32_t m_can_t;           /* depuis quand le poste peut mesurer */
    uint8_t mic, mic_why, mic_try;          /* pour l'écran */
    uint16_t mic_ms;
} d = {.out_mode = -1};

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
    d.delay_ms = duo_delay_ms(settings_get()->spk_delay);
    d.m_local = code_level(settings_get()->spk_mic & 0x7Fu, DUOCTL_MIC_LOCAL);
    d.m_remote = DUOCTL_MIC_REMOTE;
}

/* Réglages de l'enceinte dont l'adresse vient d'être apprise, ou ceux d'origine. Sous verrou. */
static void load(bool use)
{
    const spkprof_t *p = d.has_addr ? spkprof_find(d.addr, use) : NULL;
    d.delay_ms = duo_delay_ms(p ? p->delay : settings_get()->spk_delay);
    d.vol_local = p ? p->vol_local : d.has_addr ? DUOCTL_LOCAL_DEFAULT : 0;
    d.vol_remote = p ? p->vol_remote : 0;
    d.measured = p && SPKPROF_MEASURED(p);
    d.bip = p ? SPKPROF_BIP(p) : 0;
    d.m_remote = code_level(d.bip, DUOCTL_MIC_REMOTE);
    if (spkprof_dirty())
        d.changed_ms = platform_millis();
    d.seq++;
}

/* Garde les réglages en cours dans le profil de l'enceinte connue. Sous verrou. */
static void keep(bool measured)
{
    d.measured = measured;
    if (d.has_addr) {
        spkprof_put(d.addr, duo_delay_store(d.delay_ms), d.vol_local, d.vol_remote, measured, d.bip);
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

static void mic_fail(duoctl_why_t why, const char *what);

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

/* Le poste peut-il mesurer maintenant ? Sinon, pourquoi. Sous verrou. */
static duoctl_why_t mic_cannot(void)
{
    const settings_t *s = settings_get();
    uint8_t floor = settings_volume_floor(s);
    return !d.spk ? DUOCTL_WHY_SPEAKER : !d.awake ? DUOCTL_WHY_STANDBY : d.ringing ? DUOCTL_WHY_RINGING
           : d.bips ? DUOCTL_WHY_BIPS : d.m_unsupported ? DUOCTL_WHY_MODULE
           /* station qui n'est pas à 48 kHz : la mesure attend qu'on en change */
           : audio_out_rate() != 48000u ? DUOCTL_WHY_SOUND
           /* rien ne joue encore (la station s'accroche : le fondu d'allumage tient le volume à zéro, radio.c),
            * pause ou sourdine : les bips, bornés par le niveau du programme, seraient muets. La mesure attend le
            * son, et part trois secondes après son retour, fondu fini. */
           : audio_out_tap_level() <= -900 || audio_out_local_level() <= -900 ? DUOCTL_WHY_SOUND
           /* le poste se tait (réglage, volume à zéro ou sous le seuil de son ampli) : rien à accorder */
           : s->spk_duo == DUO_OFF || s->spk_duo >= DUO_MODES || !s->volume || s->volume < floor ? DUOCTL_WHY_SOUND
           : DUOCTL_WHY_NONE;
}

/* Fin de la mesure, quelle qu'elle soit. Manquée ou abandonnée pendant le bip : le programme reprend aussitôt
 * (réussie, il reprend de lui-même à la fin de l'écoute). */
static void mic_end(duoctl_mic_t result, duoctl_why_t why)
{
    if (d.m_state == M_FLASH && result != DUOCTL_MIC_OK)
        audio_out_flash(0, 0, 0);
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
    audio_out_flash_arm(false);
    LOCK();
    d.m_state = M_IDLE;
    d.m_pending = d.m_asked = d.m_cancel = false;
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

/* Un essai commence : l'ampli du poste allumé quel que soit le volume, l'enceinte tenue éveillée */
static void mic_begin(uint32_t now)
{
    audio_out_amp_need(MIC_AMP_MS);
    audio_out_flash_arm(true);
    LOCK();
    d.m_state = M_AMP;
    d.m_t = now;
    d.mic = DUOCTL_MIC_RUNNING;
    d.mic_try = (uint8_t)(d.m_tries + 1u);
    d.seq++;
    UNLOCK();
}

/* Demande l'écoute au module ; le bip part à son « MIC PRET » */
static void mic_ask(uint32_t now)
{
    char m[40];
    unsigned expect = d.m_have_prev ? d.m_prev : d.delay_ms, min = MIC_MIN_MS, max = DUO_DELAY_MAX_MS;
    if (!d.m_wide) {
        min = expect > MIC_BEFORE_MS + MIC_MIN_MS ? expect - MIC_BEFORE_MS : MIC_MIN_MS;
        max = expect + MIC_AFTER_MS > DUO_DELAY_MAX_MS ? DUO_DELAY_MAX_MS : expect + MIC_AFTER_MS;
    }
    unsigned cut = (max > d.delay_ms ? max - d.delay_ms : 0u) + MIC_CUT_MS;
    d.m_listen = (uint16_t)(cut < MIC_CUT_MIN_MS ? MIC_CUT_MIN_MS : cut);
    d.m_rec = (uint16_t)(MIC_LEAD_MS + MIC_GAP_MS + max + MIC_TAIL_MS + 20u);
    snprintf(m, sizeof m, "MIC ECOUTE %u %u %u", (unsigned)d.m_rec, min, max);
    if (!btlink_send(m))
        return;                 /* file de la liaison pleine : au tour suivant */
    d.m_state = M_ASK;
    d.m_heard = false;
    d.m_t = now;
    LOG("bt", "synchro par les micros du module : essai %u, bip de l'enceinte attendu de %u à %u ms après celui du poste",
        (unsigned)d.m_tries + 1u, min, max);
}

/* « MIC PRET » : le module enregistre. Le bip part, chaque côté à son niveau. */
static void mic_fire(void)
{
    /* jamais beaucoup plus fort que le programme : la nuit, à bas volume, un bip réglé de jour réveillerait */
    int cap = audio_out_tap_level() + MIC_OVER_PROGRAM, r = d.m_remote, l = d.m_local;
    if (cap > cap_remote())
        cap = cap_remote();
    d.m_capped = r > cap;
    if (r > cap)
        r = cap;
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
    if (!audio_out_flash(d.m_listen, (int16_t)l, (int16_t)r)) {
        d.m_tries++;
        mic_fail(DUOCTL_WHY_SOUND, "la station écoutée n'est pas à 48 kHz");     /* (en M_ASK : « MIC ANNULE » part) */
        return;
    }
    d.m_state = M_FLASH;
    d.m_t = platform_millis();
}

/* Niveaux des bips de la fois suivante, d'après ce que le module a entendu de ceux-ci. `remote` : le bip
 * de l'enceinte a été trouvé. Les niveaux qui ont assez bougé sont gardés. */
static int16_t clamp_local(int l)
{
    return (int16_t)(l > MIC_LOCAL_MAX ? MIC_LOCAL_MAX : l < MIC_LOCAL_MIN ? MIC_LOCAL_MIN : l);
}

static int16_t clamp_remote(int r)
{
    return (int16_t)(r > 0 ? 0 : r < MIC_REMOTE_MIN ? MIC_REMOTE_MIN : r);
}

/* Niveaux des bips de la fois suivante, d'après ce que le module a entendu de ceux-ci. `remote` : le bip de
 * l'enceinte a été trouvé. `loud` : bip trop fort pour les micros, 1 le poste, 2 l'enceinte. Un bip retenu par
 * le volume d'écoute n'est jamais monté : il ne jouerait pas plus fort. */
static void mic_levels(int lvl_local, int net_local, bool remote, int lvl_remote, int net_remote, int noise, unsigned loud)
{
    if (loud & 1u) {
        d.m_local = clamp_local(d.m_used_local - MIC_LOWER_LOUD);
    } else if (net_local >= MIC_NET_FOUND) {
        int dl = (MIC_LOCAL_TARGET - lvl_local) / 2;
        dl = dl > 60 ? 60 : dl < -60 ? -60 : dl;
        if (net_local < 500 && lvl_local < MIC_LOCAL_TARGET && dl < 30)
            dl = 30;            /* peu net et faible : le programme de l'enceinte, qui joue encore, le couvre presque */
        if (d.m_capped_local && dl > 0)
            dl = 0;
        d.m_local = clamp_local((d.m_capped_local ? d.m_used_local : d.m_local) + dl);
    }
    if (loud & 2u) {
        d.m_remote = clamp_remote(d.m_used_remote - MIC_LOWER_LOUD);
    } else if (remote) {
        int r = d.m_remote;
        if (net_remote < MIC_NET_LOW && !d.m_capped)
            r += 40;
        else if (net_remote > MIC_NET_HIGH && lvl_remote - noise > 250)
            r = (d.m_capped ? d.m_used_remote : r) - 30;
        d.m_remote = clamp_remote(r);
    }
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
    LOG("bt", "synchro par les micros du module : essai %u manqué, %s ; prochains bips à %d et %d dixièmes de dB",
        (unsigned)d.m_tries, what, d.m_local, d.m_remote);
    d.m_wide = true;
    d.m_state = M_PAUSE;
    d.m_t = platform_millis();
}

static void mic_ok(long tenths, int lvl_local, int lvl_remote, int net_local, int net_remote, int noise, unsigned loud)
{
    unsigned ms = (unsigned)((tenths + 5) / 10);
    mic_levels(lvl_local, net_local, true, lvl_remote, net_remote, noise, loud);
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
        d.m_wide = false;       /* la suivante autour de celle-ci */
        d.m_state = M_PAUSE;
        d.m_t = platform_millis();
        return;
    }
    d.m_tries++;
    mic_levels_keep();
    LOCK();
    unsigned was = d.delay_ms;
    if (d.m_asked)
        ms = (ms + d.m_prev + 1u) / 2u;
    d.delay_ms = (uint16_t)ms;  /* à la milliseconde, pour cette connexion ; le profil le garde par pas de 5 ms */
    d.mic_ms = (uint16_t)ms;
    keep(d.measured);
    UNLOCK();
    LOG("bt", "poste et enceinte, synchronisés par les micros du module : poste retardé de %u ms (%u avant)", ms, was);
    (void)was;
    mic_end(DUOCTL_MIC_OK, DUOCTL_WHY_NONE);
}

static void mic_err(const char *a)
{
    char word[12] = "";
    int lvl_local = 0, net_local = 0, net_remote = 0;
    unsigned loud = 0;
    sscanf(a, "%11s %d %d %d %u", word, &lvl_local, &net_local, &net_remote, &loud);
    if (!strcmp(word, "ENCEINTE")) {
        mic_levels(lvl_local, net_local, false, 0, 0, 0, loud);
        bool capped = d.m_capped;
        if (loud & 2u) {
            /* trop fort : pas reconnu (mic_levels l'a baissé) */
            mic_again(DUOCTL_WHY_LOUD, "bip de l'enceinte trop fort pour les micros", true);
            return;
        }
        if (!capped)
            d.m_remote = clamp_remote(d.m_remote + 60);
        /* bip retenu par le niveau du programme (écoute à bas volume) : on n'insiste pas, sauf demande à l'écran */
        mic_again(DUOCTL_WHY_REMOTE, capped ? "bip de l'enceinte pas entendu, et retenu par le volume d'écoute" : "bip de l'enceinte pas entendu",
                  !capped || d.m_asked);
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

/* Message « MIC … » du module */
static void mic_event(const char *a)
{
    long t;
    int v[5];
    unsigned loud = 0;
    if (!strcmp(a, "PRET")) {
        if (d.m_state == M_ASK)
            mic_fire();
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
    duoctl_why_t no = mic_cannot();
    bool cancel = d.m_cancel, pending = d.m_pending;
    d.m_cancel = false;
    UNLOCK();
    if (no)
        d.m_can_t = now;
    if (d.m_state != M_IDLE && (no || cancel)) {
        /* l'enceinte s'en va, un réveil sonne, le poste passe en veille, ou on a renoncé à l'écran */
        if (no == DUOCTL_WHY_SPEAKER || cancel)
            mic_end(DUOCTL_MIC_NONE, DUOCTL_WHY_NONE);
        else
            mic_fail(no, "le poste ne peut plus mesurer");
        return;
    }
    switch (d.m_state) {
    case M_IDLE:
        /* (rien tant que le poste ne peut pas : la mesure attend, et le délai de pose repart ensuite) */
        if (pending && (cancel || no == DUOCTL_WHY_SPEAKER))
            mic_end(DUOCTL_MIC_NONE, DUOCTL_WHY_NONE);
        else if (pending && !no && now - d.m_can_t >= DUOCTL_MIC_SETTLE_MS)
            mic_begin(now);
        break;
    case M_AMP:
        if (audio_out_amp_ready())
            mic_ask(now);
        else if (now - d.m_t >= MIC_AMP_WAIT_MS)
            mic_again(DUOCTL_WHY_SOUND, "l'ampli du poste ne démarre pas", false);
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

duoctl_why_t duoctl_mic_start(void)
{
    LOCK();
    duoctl_why_t why = mic_cannot();
    if (!why) {
        d.m_asked = d.m_pending = true;
        d.m_cancel = false;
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
    if (!on && !d.m_asked && d.m_state == M_IDLE)
        d.m_pending = false;
    d.seq++;
    UNLOCK();
    settings_save();
}

bool duoctl_event(const char *m)
{
    if (!strncmp(m, "MIC ", 4)) {
        mic_event(m + 4);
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
    /* L'enceinte vient de se relier : son retard n'est plus celui de la dernière fois. Il sera mesuré par les
     * micros du module dès que le poste le peut (mic_tick), écoute courte si elle l'a déjà été. */
    if (speaker_on && !was_on) {
        d.m_pending = !(settings_get()->spk_mic & 0x80u);
        d.m_asked = d.m_cancel = d.m_have_prev = false;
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
}
