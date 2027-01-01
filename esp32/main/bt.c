#include "bt.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "avdtp_garde.h"
#include "btlink_proto.h"
#include "btstack.h"
#include "btstack_port_esp32.h"
#include "classic/btstack_sbc_bluedroid.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hci_dump.h"
#include "hci_dump_embedded_stdout.h"
#include "link.h"
#include "memoire.h"
#include "traces.h"
#include "nvs.h"
#include "sbclen.h"
#include "sdkconfig.h"

/* Les deux rôles A2DP à la fois, avec la pile BTstack (celle d'ESP-IDF n'en tient qu'un) :
 *
 *   récepteur : un téléphone se connecte au poste ; son son, décodé ici, part vers la radio par
 *               la liaison (audio_phone). Par AVRCP on lit le titre du morceau et on commande
 *               son lecteur ;
 *   émetteur  : le poste se connecte à l'enceinte choisie et lui envoie, encodé ici en SBC à
 *               44,1 kHz, le son que la radio lui passe par la liaison (audio_spk).
 *
 * La radio reste le centre : quand le téléphone joue et qu'une enceinte est reliée, son son
 * fait l'aller-retour téléphone → modem → radio → modem → enceinte. La radio y applique son
 * volume et son rattrapage d'horloge, et peut couper l'enceinte pour une sonnerie.
 *
 * BTstack tourne dans sa propre tâche ; les commandes de la radio y sont passées par une file.
 * L'enceinte choisie est gardée en NVS (espace « bt »), les clés d'appairage aussi (espace
 * « BTstack », géré par la pile). */

static const char *TAG = "bt";

#define NVS_NS "bt"
/* Classe d'appareil. Les téléphones doivent voir un haut-parleur ; mais une enceinte qui voit
 * appeler un haut-parleur le prend pour l'autre moitié d'une paire stéréo (TWS) et refuse notre
 * configuration (vu avec une PatSound) : face à elle, le poste se présente en téléphone. */
#define COD_SPEAKER 0x240414u
#define COD_PHONE 0x5A020Cu

#define SPK_TRIES 3               /* essais annoncés à la radio, puis « SPK FAIL » */
#define SPK_RETRY_MS 4000
#define SPK_BG_RETRY_MS 60000     /* ensuite, un essai discret par minute, téléphone muet */
#define SPK_CONNECT_TIMEOUT_MS 25000
#define SPK_ADOPT_CHECK_MS 1500   /* liaison ouverte par l'enceinte : temps laissé à la pile avant de s'en mêler */
#define SPK_REJECT_GRACE_MS 3000  /* demande refusée par l'enceinte : temps qu'on lui laisse pour configurer elle-même */
#define SPK_ROLE_WAIT_MS 1000     /* rôle de maître demandé au téléphone : temps laissé au changement avant d'appeler */
/* Causes d'un échec propres au modem, à côté de celles de BTstack (contrôleur, L2CAP) : elles
 * suivent « SPK FAIL », et la radio, boîtier fermé, n'a qu'elles pour dire ce qui s'est passé. */
#define SPK_ERR_NO_STREAM 0xF1    /* reliée, mais le flux ne s'est pas ouvert à temps */
#define SPK_ERR_REJECTED 0xA0     /* + numéro de la demande AVDTP que l'enceinte a refusée (3 : configuration) */
#define TX_TIMER_MS 10
#define SBC_STORAGE 1030
#define AVRCP_CONNECT_DELAY_MS 2000
#define SPK_VOL_DELAY_MS 1500     /* flux parti depuis ce temps : la commande de volume, si l'enceinte ne l'a pas ouverte */
#define SPK_VOL_RETRY_MS 300      /* demande refusée par la pile (une autre est en cours) : on la refait */
#define SPK_VOL_TRIES 10
#define SPK_VOL_ANSWER_MS 3000    /* sans réponse de l'enceinte passé ce temps : elle ne se laisse pas régler */
#define SPK_VOL_MAX 127
#define SPK_VOL_SAY_MS 5000       /* dit à la radio, puis redit deux fois : un message peut se perdre */
#define SPK_VOL_SAYS 3
#define DEV_NAME_MAX 37
#define META_MAX 40               /* octets d'un titre, d'un artiste, d'un album envoyés à la radio */

static TaskHandle_t task;
static volatile bool on;
static volatile bool loop_ready;   /* la boucle de BTstack accepte des appels d'autres tâches */
static QueueHandle_t cmd_q;
static void cmd_cb(void *ctx);
static btstack_context_callback_registration_t cmd_reg = {.callback = cmd_cb};
static btstack_packet_callback_registration_t hci_reg;
static bool scanning;
static uint32_t scan_until;        /* la recherche s'arrête seule passé cet instant (ms de BTstack) */
#define SCAN_MAX_MS 120000u

static uint8_t sdp_sink[150], sdp_source[150], sdp_avrcp_ct[200];

/* ---------------------------------------------------------------- téléphone (récepteur) */

/* SBC : 44,1 ou 48 kHz (0x30), tous modes (0x0F). Pas 16 ni 32 kHz : la suite ne sait pas les jouer. */
static uint8_t sink_caps[] = {0x3F, 0xFF, 2, 53};
static uint8_t sink_config[4];
static uint8_t sink_seid;

static struct {
    bool connected, playing;
    uint16_t a2dp_cid, avrcp_cid;
    hci_con_handle_t handle;
    bool role_asked;   /* le rôle de maître lui a déjà été demandé (une fois par connexion) */
    bd_addr_t addr;
    char name[DEV_NAME_MAX];
    char title[META_MAX + 1], artist[META_MAX + 1], album[META_MAX + 1];
} phone;

static const btstack_sbc_decoder_t *dec;
static btstack_sbc_decoder_bluedroid_t dec_ctx;
static btstack_timer_source_t avrcp_timer, meta_timer;
static int meta_tries;

/* ---------------------------------------------------------------- enceinte (émetteur) */

static uint8_t source_caps[] = {(AVDTP_SBC_44100 << 4) | AVDTP_SBC_JOINT_STEREO | AVDTP_SBC_STEREO, 0xFF, 2, 53};
static uint8_t source_config[4];
static avdtp_stream_endpoint_t *source_ep;
static uint8_t source_seid;

typedef enum { SPK_IDLE, SPK_CONNECTING, SPK_STREAMING } spk_state_t;

typedef struct {
    bd_addr_t addr;
    char name[DEV_NAME_MAX];
} spk_id_t;

static struct {
    volatile spk_state_t state;
    bool want;        /* une enceinte est choisie */
    bool known;       /* elle a déjà été reliée : on la garde, et on la rappelle si elle disparaît */
    spk_id_t id;
    uint16_t cid;     /* liaison AVDTP en cours (établie ou en train de l'être) */
    int tries;
    bool announce;    /* l'essai en cours est montré à la radio */
    bool pending;     /* une autre enceinte est demandée : on s'y connecte dès que l'actuelle est lâchée */
    spk_id_t next;
    uint8_t last_status;
    bool start_asked; /* le démarrage du flux est demandé à l'enceinte pour l'essai en cours */
    hci_con_handle_t handle;    /* sa liaison, pour savoir pourquoi elle tombe */
} spk = {.handle = HCI_CON_HANDLE_INVALID};

/* Volume propre de l'enceinte. Beaucoup n'ont pas de bouton (KALLSUP d'IKEA) et gardent, sans qu'on le leur
 * dise, un volume bien plus bas que leur maximum ; d'autres l'ont, et leur réglage s'ajoute à celui du poste
 * sans qu'on le voie. Une fois le flux parti, le poste leur demande donc leur maximum (« volume absolu »
 * d'AVRCP), une fois par liaison : son propre volume fait le reste. */
static struct {
    uint16_t cid;               /* liaison AVRCP avec l'enceinte, ouverte par elle ou par le poste ; 0 : aucune */
    bool asked;                 /* le poste est en train de l'ouvrir, vers `addr` */
    bd_addr_t addr;
    bool sent;                  /* demande partie, réponse attendue */
    bool done;                  /* répondu, ou renoncé : rien de plus pour cette liaison */
    int tries, says;
    int8_t level;               /* BT_SPK_VOL_UNKNOWN, BT_SPK_VOL_REFUSED, ou le volume qu'elle annonce (0 à 127) */
} spkvol = {.level = BT_SPK_VOL_UNKNOWN};

static btstack_timer_source_t spk_timer, spk_watchdog, spk_check, spkvol_timer;
static uint32_t spk_watch_ms;      /* délai de garde en cours (25 s, ou 3 s après un refus) : pour la trace */
static const btstack_sbc_encoder_t *enc;
static btstack_sbc_encoder_bluedroid_t enc_ctx;
/* Octets d'une trame SBC, calculés à la configuration (sbclen.h) : l'encodeur répond zéro tant qu'il n'a
 * rien encodé. Diviser par sa réponse arrêtait le module à la première trame envoyée à une enceinte
 * (IntegerDivideByZero, poste du 26/12/2026 ; tous les modules depuis le 18/12/2026, jusqu'au 0.15.0). */
static uint16_t sbc_len;
static struct {
    btstack_timer_source_t timer;
    uint32_t last_ms, frac;
    uint32_t samples_ready;
    int max_payload;
    uint8_t sbc[SBC_STORAGE];
    uint16_t sbc_count;
    uint8_t frames;            /* trames SBC rangées dans `sbc` : 15 au plus, leur nombre tient sur 4 bits */
    uint8_t per_packet;        /* trames par paquet : ce qu'il en tient au débit le plus haut, à tous les débits */
    bool ready_to_send;
    uint32_t asked_ms;         /* depuis quand le paquet attend que la liaison radio le prenne */
    uint32_t rtp_ts;
} tx;
static volatile uint32_t spk_out_frames, spk_silence, spk_packets, spk_late;
static volatile uint32_t spk_wait_max;     /* la plus longue de ces attentes, en ms (bt_stats_log) */
static volatile uint32_t spk_late_max;     /* le plus grand retard du son dû à l'enceinte, au-dessus de l'ordinaire, en ms */

/* Le son vers l'enceinte a été interrompu : la liaison radio l'a retenu, ou il a été suspendu (un téléphone
 * se relie, l'enceinte a mis le flux en pause). L'enceinte a alors vidé son avance, puis l'a refaite à sa
 * façon : son retard n'est plus celui que la radio a mesuré, et le poste et elle ne jouent plus ensemble
 * (poste du 28/12/2026). La radio en est prévenue (« MIC REFAIRE ») et mesure de nouveau, cinq secondes après
 * le dernier de ces messages. Pas pendant les cinq premières secondes : la radio mesure d'elle-même à chaque
 * connexion.
 *
 * Ce qui compte pour l'enceinte, c'est le RETARD du son : ce qui lui est dû à cet instant et qu'elle n'a pas
 * encore reçu. Il a trois parts : ce qui reste à encoder, le paquet qui attend son tour, et les paquets de son
 * confiés au contrôleur, qu'il garde tant que l'enceinte ne les a pas reçus (`air`). Jusqu'au module 0.19.0,
 * seul un paquet resté 150 ms à attendre son tour comptait pour une interruption. Deux trous passaient donc
 * sans que la radio le sache, et l'enceinte restait décalée (poste du 01/01/2027 : « à chaque trou dans la
 * transmission je constate une désynchro ») : celui que le contrôleur encaisse seul, parce qu'il prend encore
 * plusieurs paquets quand plus rien ne passe, et celui que font des attentes courtes qui s'ajoutent (chaque
 * paquet retenu 100 ms, et le son a vite une demi-seconde de retard sans qu'un seul ait attendu 150 ms).
 *
 * Ce retard se juge au-dessus de l'ORDINAIRE (`lag.base`), le plus petit retard que cette liaison donne : un
 * contrôleur qui garde chaque paquet 80 ms, radio partagée avec le Wi-Fi, donne 100 ms de retard en permanence
 * sans que l'enceinte manque de rien. À SPK_LATE_MS au-dessus, l'avance de l'enceinte a pu y passer : c'est dit
 * à la radio une fois le retard fini, ou toutes les deux secondes tant qu'il dure.
 *
 * Trois règles, chacune née d'un défaut montré par la relecture du 01/01/2027 :
 * - Un retard est FINI quand il est resté une seconde sous le seuil, pas quand il est retombé tout en bas : sur
 *   une liaison qui donne d'ordinaire des à-coups de 80 ou 100 ms, il n'y retombe jamais, le message était
 *   redit toutes les deux secondes sans fin, et la radio, qui attend cinq secondes de calme, ne mesurait plus.
 * - L'ordinaire ne suit pas le retard. Il est cherché pendant les cinq premières secondes du flux ; ensuite il
 *   ne monte qu'à la fin d'un retard (il devient le plus petit retard de la seconde de calme : l'enceinte a
 *   refait son avance à ce niveau-là), et ne descend que vers un niveau retrouvé dans chacune des trois
 *   dernières secondes (à la fin d'un trou tous les paquets gardés passent d'un coup, et le retard tombe un
 *   instant ; sur une liaison aux à-coups, lui ne retombe tout en bas qu'un instant par à-coup). Un ordinaire qui
 *   montait de lui-même avalait les retards lents : trois marches de 100 ms à quinze secondes d'écart, 330 ms
 *   en tout, sans un message. S'il est monté de SPK_LATE_MS ou plus à la fin d'un retard, sa retombée est dite
 *   aussi (`lag.high`) : un retard de deux minutes n'était dit « fini » qu'en son milieu.
 * - Une liaison AGITÉE (`lag.busy` : cinq messages en trente secondes, retards et retombées) ne fait pas crier
 *   sans fin : le seuil passe à ce qu'elle fait d'ordinaire (le plus grand retard des dix secondes d'avant)
 *   plus SPK_LATE_ROOM_MS, jusqu'à ce qu'elle se calme. (Troisième relecture : un contrôleur qui garde les
 *   paquets 250 ms pendant quatre secondes, puis 20 ms pendant quatre, faisait dire un retard et une retombée
 *   à chaque tour, sans fin, et la radio n'avait jamais ses cinq secondes de calme.)
 * Et un retard qui dure depuis deux secondes alors que les paquets partent à l'heure (rien n'attend d'être
 * encodé : tout le retard est dans le contrôleur) s'est POSÉ : il est fini lui aussi, et devient l'ordinaire.
 * C'est le cas d'un contrôleur qui se met à garder les paquets plus longtemps (le Wi-Fi s'allume). Pas celui
 * d'un blocage, où plus rien ne part : il est redit tant qu'il dure, pour que la radio ne mesure pas au
 * milieu. */
#define SPK_LATE_MS 150u
#define SPK_LATE_CALM_MS 1000u
#define SPK_LATE_FIND_MS 10u        /* au départ du flux, l'ordinaire monte d'une milliseconde par ce temps */
#define SPK_LATE_ROOM_MS 50u
#define SPK_LATE_MANY 5u
#define SPK_LATE_MANY_MS 30000u
#define SPK_LATE_PEAK_MS 10000u
#define SPK_GAP_WARM_MS 5000u
#define SPK_GAP_EVERY_MS 2000u      /* un message au plus par deux secondes */
#define SPK_USUAL_MS 30000u         /* l'ordinaire est écrit au journal ce temps après le départ du flux */
static uint32_t spk_started_ms, spk_gap_said_ms, spk_gaps;
static bool spk_gap_said;

/* Paquets de son confiés au contrôleur et que l'enceinte n'a pas encore reçus. La pile compte, par liaison,
 * les paquets en route (num_packets_sent), mais de toute sorte : les réponses de signalisation y sont aussi,
 * et six d'entre elles passaient pour 120 ms de son en retard (relecture du 01/01/2027). Les paquets d'une
 * liaison passent dans l'ordre. Chaque paquet de son reçoit donc son rang parmi tous ceux partis sur la
 * liaison (ceux que le contrôleur a dit passés, plus ceux en route, lui compris), et il est passé quand le
 * contrôleur en a dit passés autant (« Number Of Completed Packets », hci_handler). */
#define SPK_AIR_MAX 24u             /* au-delà le son a déjà un tiers de seconde de retard : le compte s'arrête là */
static struct {
    hci_con_handle_t handle;        /* la liaison de l'enceinte, telle que la pile la connaît */
    uint32_t done;                  /* paquets de cette liaison que le contrôleur a dit passés */
    uint32_t top;                   /* le plus haut rang donné */
    uint32_t seq[SPK_AIR_MAX];      /* rang de chaque paquet de son en route */
    uint8_t frames[SPK_AIR_MAX];    /* et ses trames */
    uint8_t first, count;
} air;

enum { LAG_LINK, LAG_PHONE, LAG_PAUSE, LAG_FELL };
static struct {
    /* l'ordinaire */
    bool based;
    uint32_t base;      /* en ms */
    uint32_t rise_at;
    uint32_t f_lo[4], f_at;     /* plus petit retard de la seconde en cours et des trois d'avant */
    uint8_t f_n;
    uint32_t high;      /* niveau où l'ordinaire est monté d'un coup, à la fin d'un retard ; 0 : aucun */
    /* liaison agitée */
    bool busy;
    uint32_t peak, peak_now, peak_at;   /* plus grand retard des dix secondes d'avant, de celles en cours */
    uint32_t said_at[SPK_LATE_MANY - 1u];   /* instants des derniers messages (retards et retombées) */
    uint8_t said_n;
    /* le retard en cours, et ce qui reste à dire à la radio */
    bool on;            /* le son est en retard en ce moment */
    bool calm;          /* … mais sous le seuil depuis `calm_at` */
    uint32_t calm_at;
    uint32_t w_lo[2], w_at;     /* plus petit retard de la dernière seconde, par moitiés */
    bool owed;          /* une interruption reste à dire à la radio */
    uint8_t why;        /* LAG_LINK : retard pris sur la liaison radio ; LAG_FELL : retard retombé ; sinon suspension */
    uint32_t since;     /* début de ce qui reste à dire */
    uint32_t max;       /* le plus grand retard depuis, au-dessus de l'ordinaire, en ms */
    uint32_t air;       /* le plus grand nombre de paquets de son gardés par le contrôleur depuis */
    uint32_t held;      /* durée de la suspension, ou retard retombé, en ms */
    /* relevé de l'ordinaire pour le journal, une fois par connexion */
    uint32_t born, lo, hi, air_hi;
    bool seen, told;
} lag;

/* La liaison de l'enceinte. (Par son adresse : le numéro de liaison n'est pas retenu quand l'appareil était
 * déjà relié au moment où il a été choisi pour enceinte.) */
static hci_connection_t *spk_link(void)
{
    return hci_connection_for_bd_addr_and_type(spk.id.addr, BD_ADDR_TYPE_ACL);
}

/* Un paquet de son de `frames` trames vient d'être confié au contrôleur */
static void air_sent(uint8_t frames)
{
    hci_connection_t *c = spk_link();
    if (!c)
        return;
    if (air.handle != c->con_handle) {      /* (autre liaison : le compte repart) */
        air.handle = c->con_handle;
        air.done = air.top = 0;
        air.count = 0;
    }
    if (air.count == SPK_AIR_MAX) {         /* (plein : le plus ancien est oublié) */
        air.first = (uint8_t)((air.first + 1u) % SPK_AIR_MAX);
        air.count--;
    }
    /* Son rang. Il ne peut qu'avancer : quand le contrôleur est plein, la pile donne la main dès qu'il rend
     * compte d'un paquet passé, avant que ce compte rendu arrive ici (L2CAP le reçoit le premier), et `done`
     * a alors un compte rendu de retard. */
    uint32_t rank = air.done + c->num_packets_sent;
    if ((int32_t)(rank - air.top) <= 0)
        rank = air.top + 1u;
    air.top = rank;
    unsigned i = (air.first + air.count) % SPK_AIR_MAX;
    air.seq[i] = rank;
    air.frames[i] = frames;
    air.count++;
}

/* Le contrôleur dit `n` paquets de la liaison `handle` passés */
static void air_done(hci_con_handle_t handle, uint16_t n)
{
    if (handle != air.handle)
        return;
    air.done += n;
    while (air.count && (int32_t)(air.done - air.seq[air.first]) >= 0) {
        air.first = (uint8_t)((air.first + 1u) % SPK_AIR_MAX);
        air.count--;
    }
}

/* Trames de son gardées par le contrôleur, et en combien de paquets */
static uint32_t air_frames(uint32_t *packets)
{
    hci_connection_t *c = spk_link();
    uint32_t n = c && c->con_handle == air.handle ? air.count : 0, frames = 0;
    if (n && n > c->num_packets_sent)
        n = c->num_packets_sent;    /* (jamais plus que ce que la pile compte en route, de toute sorte) */
    for (uint32_t k = 1; k <= n; k++)
        frames += air.frames[(air.first + air.count - k) % SPK_AIR_MAX];
    *packets = n;
    return frames;
}

/* `what` : ce qui est arrivé, pour le journal du poste. Rend vrai si c'est dit à la radio. */
static bool spk_gap(uint32_t ms, const char *what)
{
    uint32_t now = btstack_run_loop_get_time_ms();
    if (spk.state != SPK_STREAMING || now - spk_started_ms < SPK_GAP_WARM_MS)
        return false;
    if (spk_gap_said && now - spk_gap_said_ms < SPK_GAP_EVERY_MS)
        return false;
    spk_gap_said = true;
    spk_gap_said_ms = now;
    /* au journal les cinq premières fois, puis une fois sur trente : une liaison qui bloque sans cesse ne le
     * remplit pas (la radio, elle, est prévenue à chaque fois) */
    if (spk_gaps < 5 || spk_gaps % 30u == 0)
        ESP_LOGW(TAG, "enceinte : %s ; retard à mesurer de nouveau (%lu fois)", what, (unsigned long)spk_gaps + 1u);
    spk_gaps++;
    link_event("MIC REFAIRE %lu", (unsigned long)ms);
    return true;
}

/* Le flux a été suspendu depuis `since` : à dire à la radio, à son tour (spk_late_watch) */
static void lag_owe(uint32_t now, uint32_t since, uint8_t why)
{
    if (!lag.owed) {
        lag.owed = true;
        lag.since = since;
        lag.max = lag.air = 0;
    }
    lag.held = now - since;
    lag.why = why;
}

/* Débit du son vers l'enceinte. Le module n'a qu'une radio : quand elle sert aussi un téléphone qui joue,
 * ou le Wi-Fi, le temps d'antenne manque, et c'est le son de l'enceinte qui se hache (poste du 28/12/2026 :
 * « encore bien pire » téléphone et enceinte ensemble, « pire » en Wi-Fi). Le son part alors en « qualité
 * moyenne » de la norme A2DP (bitpool 35 : 229 kbit/s au lieu de 328), soit un tiers de temps d'antenne en
 * moins ; seul avec l'enceinte, le module garde le débit le plus haut qu'elle accepte. Le débit se lit dans
 * chaque trame SBC : il change d'un paquet à l'autre sans rien renégocier. */
#define SPK_BITPOOL_SHARED 35
#define SPK_BITPOOL_HOLD_MS 2000u   /* pas deux changements en moins de temps que cela */
static struct {
    uint8_t blocks, subbands, min_bp, max_bp, bp;
    btstack_sbc_allocation_method_t alloc;
    btstack_sbc_channel_mode_t mode;
    uint32_t rate, changed_ms;
} spk_sbc;
static volatile bool wifi_shares;   /* le Wi-Fi est allumé (bt_radio_shared, depuis net.c) */

static uint8_t spk_bitpool_wanted(void)
{
    uint8_t bp = spk_sbc.max_bp;
    if (((phone.connected && phone.playing) || wifi_shares) && bp > SPK_BITPOOL_SHARED)
        bp = SPK_BITPOOL_SHARED;
    if (bp < spk_sbc.min_bp)
        bp = spk_sbc.min_bp;
    return bp < 2 ? 2 : bp;     /* (le plus petit que l'encodeur accepte) */
}

static void spk_bitpool_set(uint8_t bp)
{
    enc->configure(&enc_ctx, SBC_MODE_STANDARD, spk_sbc.blocks, spk_sbc.subbands, spk_sbc.alloc, spk_sbc.rate, bp, spk_sbc.mode);
    sbc_len = sbc_frame_len(spk_sbc.blocks, spk_sbc.subbands, spk_sbc.mode, bp);
    if (spk_sbc.bp && bp != spk_sbc.bp)
        ESP_LOGI(TAG, "enceinte : débit du son %s (bitpool %u)", bp < spk_sbc.bp ? "réduit, la radio du module est partagée" : "rétabli", bp);
    spk_sbc.bp = bp;
    spk_sbc.changed_ms = btstack_run_loop_get_time_ms();
}

static void spk_connect(bool announce);
static void spk_schedule(uint32_t ms);
static void spk_released(void);
static void spk_take_pending(void);
static void spk_check_cb(btstack_timer_source_t *t);

/* Dans `ms`, la suite de la demande de volume (spkvol_cb) */
static void spkvol_after(uint32_t ms);
static void spkvol_reset(void);

/* Lâche la liaison en cours avec l'enceinte. Sa fin arrive par un événement ; si BTstack n'a
 * rien à couper (appel encore en cours), on la constate tout de suite. */
static void spk_drop(void)
{
    if (spk.cid && a2dp_source_disconnect(spk.cid) != ERROR_CODE_SUCCESS)
        spk_released();
}

/* ---------------------------------------------------------------- outils */

static const char *addr_str(const bd_addr_t a)
{
    return bd_addr_to_str(a);   /* tampon statique de BTstack : à utiliser tout de suite */
}

/* Longueur à garder pour tenir en `max` octets sans couper un caractère UTF-8 */
static int utf8_cut(const uint8_t *s, int len, int max)
{
    if (len <= max)
        return len;
    while (max > 0 && (s[max] & 0xC0) == 0x80)
        max--;
    return max;
}

/* Classe d'appareil des derniers appareils qui se sont connectés d'eux-mêmes : une enceinte qui
 * se reconnecte toute seule ne doit pas passer pour un téléphone */
static struct {
    bd_addr_t addr;
    uint32_t cod;
} incoming[4];
static unsigned incoming_next;

static void incoming_note(const bd_addr_t a, uint32_t cod)
{
    bd_addr_copy(incoming[incoming_next].addr, a);
    incoming[incoming_next].cod = cod;
    incoming_next = (incoming_next + 1u) % 4u;
}

/* Appareil audio (casque, enceinte) qui s'est connecté de lui-même ? */
static bool incoming_is_audio(const bd_addr_t a)
{
    for (unsigned i = 0; i < 4; i++)
        if (incoming[i].cod && !bd_addr_cmp(incoming[i].addr, a))
            return ((incoming[i].cod >> 8) & 0x1F) == 0x04;
    return false;
}

/* ---------------------------------------------------------------- enceinte gardée en NVS */

/* Clés « role » (1 : une enceinte est choisie), « spk » (adresse), « spk_name ». Les mêmes que
 * le modem Bluedroid d'avant : une enceinte choisie avec lui est reprise. */
static void spk_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return;
    uint8_t role = 0;
    size_t len = sizeof spk.id.addr, nlen = sizeof spk.id.name;
    if (nvs_get_u8(h, "role", &role) == ESP_OK && role == 1 && nvs_get_blob(h, "spk", spk.id.addr, &len) == ESP_OK &&
        len == sizeof spk.id.addr) {
        spk.want = spk.known = true;
        if (nvs_get_str(h, "spk_name", spk.id.name, &nlen) != ESP_OK)
            spk.id.name[0] = 0;
    }
    nvs_close(h);
}

static void spk_save(bool want)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    nvs_set_u8(h, "role", want ? 1 : 0);
    if (want) {
        nvs_set_blob(h, "spk", spk.id.addr, sizeof spk.id.addr);
        nvs_set_str(h, "spk_name", spk.id.name);
    }
    nvs_commit(h);
    nvs_close(h);
}

/* ---------------------------------------------------------------- émission vers l'enceinte */

static void send_media(void)
{
    tx.ready_to_send = false;
    uint32_t waited = btstack_run_loop_get_time_ms() - tx.asked_ms;
    if (waited > spk_wait_max)
        spk_wait_max = waited;
    if (!tx.frames)
        return;
    tx.sbc[0] = tx.frames;  /* en-tête SBC du paquet A2DP : nombre de trames */
    a2dp_source_stream_send_media_payload_rtp(spk.cid, source_seid, 0, tx.rtp_ts, tx.sbc, tx.sbc_count + 1);
    air_sent(tx.frames);
    tx.rtp_ts += tx.frames * enc->num_audio_frames(&enc_ctx);
    tx.sbc_count = 0;
    tx.frames = 0;
    spk_packets++;
}

/* Encode ce qui est dû, un paquet au plus : le son de la radio, du silence s'il manque */
static void fill_sbc(void)
{
    unsigned per = enc->num_audio_frames(&enc_ctx);
    while (tx.samples_ready >= per && tx.max_payload - 1 - tx.sbc_count >= sbc_len && tx.frames < tx.per_packet) {
        int16_t pcm[16 * 8 * 2];   /* 128 trames stéréo au plus (16 blocs × 8 sous-bandes) */
        uint32_t got = audio_read(audio_spk, (uint8_t *)pcm, per);
        if (got < per) {
            memset(pcm + 2 * got, 0, (per - got) * 4u);
            spk_silence += per - got;
        }
        spk_out_frames += per;
        enc->encode_signed_16(&enc_ctx, pcm, &tx.sbc[1 + tx.sbc_count]);
        uint16_t made = enc->sbc_buffer_length(&enc_ctx);   /* connue maintenant */
        if (made)
            sbc_len = made;
        tx.sbc_count += sbc_len;
        tx.frames++;
        tx.samples_ready -= per;
    }
}

/* Un téléphone se relie pendant que l'enceinte joue. Le contrôleur n'a qu'une radio : tant qu'il envoie
 * le son à l'enceinte, il lui reste peu de temps pour répondre à l'appel du téléphone, changer de rôle
 * avec lui et mener l'appairage, qui n'en finissait pas (poste du 26/12/2026). Le son vers l'enceinte
 * est donc suspendu le temps que le téléphone se relie : une seconde après qu'il l'est, ou douze
 * secondes au plus, le temps d'accepter l'appairage sur le téléphone. La radio garde son son en
 * attendant (l'anneau du module se remplit, puis elle patiente) et se recale à la reprise. */
#define PHONE_SETUP_MS 12000u
#define PHONE_SETTLE_MS 1000u
static uint32_t tx_hold_until;                              /* 0 : pas de suspension */
static bool tx_paused;                                      /* l'enceinte a mis le flux en pause… */
static uint32_t tx_paused_ms;                               /* … à cet instant */
static uint32_t tx_hold_since;                              /* son début */
static hci_con_handle_t arriving = HCI_CON_HANDLE_INVALID;  /* liaison du téléphone qui arrive */

static void tx_hold(uint32_t ms)
{
    uint32_t now = btstack_run_loop_get_time_ms(), until = now + ms;
    if (!tx_hold_until)
        tx_hold_since = now;
    tx_hold_until = until ? until : 1u;
}

/* Retard du son dû à l'enceinte, à chaque pas de la minuterie (voir SPK_LATE_MS) */
static void spk_late_watch(uint32_t now)
{
    uint32_t packets, frames = air_frames(&packets);
    uint32_t ms = (tx.samples_ready + (tx.frames + frames) * enc->num_audio_frames(&enc_ctx)) * 10u / 441u;
    bool warm = now - lag.born < SPK_GAP_WARM_MS;
    /* l'ordinaire */
    if (!lag.based) {
        lag.based = true;
        lag.base = ms;
        lag.rise_at = lag.peak_at = lag.w_at = now;
        lag.w_lo[0] = lag.w_lo[1] = ms;
    } else if (warm) {
        /* départ du flux : on le cherche, il monte de 100 ms par seconde et descend aussitôt */
        uint32_t up = (now - lag.rise_at) / SPK_LATE_FIND_MS;
        lag.base += up;
        lag.rise_at += up * SPK_LATE_FIND_MS;
        if (ms < lag.base)
            lag.base = ms;
    }
    /* (il ne descend que vers un niveau retrouvé dans chacune des trois dernières secondes) */
    if (now - lag.f_at >= 1000u || !lag.f_n) {
        lag.f_lo[3] = lag.f_lo[2];
        lag.f_lo[2] = lag.f_lo[1];
        lag.f_lo[1] = lag.f_lo[0];
        lag.f_lo[0] = ms;
        lag.f_at = now;
        if (lag.f_n < 4u)
            lag.f_n++;
        uint32_t low = lag.f_lo[1] > lag.f_lo[2] ? lag.f_lo[1] : lag.f_lo[2];
        if (lag.f_lo[3] > low)
            low = lag.f_lo[3];
        if (lag.f_n == 4u && !lag.on && low < lag.base)
            lag.base = low;
    } else if (ms < lag.f_lo[0]) {
        lag.f_lo[0] = ms;
    }
    uint32_t over = ms > lag.base ? ms - lag.base : 0;
    if (over > spk_late_max)
        spk_late_max = over;
    /* la dernière seconde */
    if (now - lag.w_at >= SPK_LATE_CALM_MS / 2u) {
        lag.w_lo[1] = lag.w_lo[0];
        lag.w_lo[0] = ms;
        lag.w_at = now;
    } else if (ms < lag.w_lo[0]) {
        lag.w_lo[0] = ms;
    }
    uint32_t w_lo = lag.w_lo[0] < lag.w_lo[1] ? lag.w_lo[0] : lag.w_lo[1];
    /* (au journal, une fois par connexion : ce qu'est l'ordinaire avec cette enceinte, pour juger des seuils) */
    if (!lag.told && !warm) {
        if (!lag.seen || ms < lag.lo)
            lag.lo = ms;
        if (ms > lag.hi)
            lag.hi = ms;
        if (packets > lag.air_hi)
            lag.air_hi = packets;
        lag.seen = true;
        if (now - lag.born >= SPK_USUAL_MS) {
            lag.told = true;
            ESP_LOGI(TAG, "enceinte : en temps ordinaire, son en retard de %lu à %lu ms, %lu paquets au plus au contrôleur (%u trames par paquet)",
                     (unsigned long)lag.lo, (unsigned long)lag.hi, (unsigned long)lag.air_hi, tx.per_packet);
        }
    }
    /* ce que la liaison fait d'ordinaire, et le seuil */
    if (now - lag.peak_at >= SPK_LATE_PEAK_MS) {
        lag.peak = lag.peak_now;
        lag.peak_now = 0;
        lag.peak_at = now;
        if (lag.busy && lag.peak + SPK_LATE_ROOM_MS <= SPK_LATE_MS) {
            lag.busy = false;
            ESP_LOGI(TAG, "enceinte : liaison radio calmée, un retard de %u ms est de nouveau dit", (unsigned)SPK_LATE_MS);
        }
    }
    if (over > lag.peak_now)
        lag.peak_now = over;
    uint32_t limit = SPK_LATE_MS;
    if (lag.busy && lag.peak + SPK_LATE_ROOM_MS > limit)
        limit = lag.peak + SPK_LATE_ROOM_MS;
    /* un retard qui s'était installé retombe */
    if (lag.high && lag.base + SPK_LATE_MS <= lag.high) {
        if (!lag.owed) {
            lag.owed = true;
            lag.since = now;
            lag.max = lag.air = 0;
        }
        lag.held = lag.high - lag.base;
        lag.why = LAG_FELL;
        lag.high = 0;
    }
    if (over >= limit && !lag.on) {
        lag.on = true;
        lag.calm = false;
        if (!lag.owed) {
            lag.owed = true;
            lag.since = now;
            lag.max = lag.air = lag.held = 0;
            lag.why = LAG_LINK;
        }
    }
    if (lag.on) {
        if (over > lag.max)
            lag.max = over;
        if (packets > lag.air)
            lag.air = packets;
        /* Fini : resté une seconde sous le seuil ; ou posé : il dure depuis deux secondes, et les paquets
         * partent à l'heure (moins de 50 ms de son attendent d'être encodées). L'enceinte a refait son avance
         * à ce niveau-là : c'est l'ordinaire à présent. */
        bool settled = now - lag.since >= SPK_GAP_EVERY_MS && tx.samples_ready < 2205u;
        if (over >= limit)
            lag.calm = false;
        else if (!lag.calm) {
            lag.calm = true;
            lag.calm_at = now;
        }
        if (settled || (lag.calm && now - lag.calm_at >= SPK_LATE_CALM_MS)) {
            lag.on = false;
            if (w_lo >= lag.base + SPK_LATE_MS)
                lag.high = w_lo;
            if (w_lo > lag.base)
                lag.base = w_lo;
        }
    }
    if (!lag.owed)
        return;
    /* Dit une fois le retard fini ; tant qu'il dure, toutes les deux secondes. Et jamais plus d'un message par
     * deux secondes : celui-ci attend son tour. */
    if (lag.on && now - lag.since < SPK_GAP_EVERY_MS)
        return;
    if (spk_gap_said && now - spk_gap_said_ms < SPK_GAP_EVERY_MS)
        return;
    char what[112];
    if (lag.why == LAG_LINK)
        snprintf(what, sizeof what, "son en retard de %lu ms au plus en %lu ms (ordinaire %lu ms, contrôleur %lu paquets)%s",
                 (unsigned long)lag.max, (unsigned long)(now - lag.since), (unsigned long)lag.base, (unsigned long)lag.air,
                 lag.on ? ", encore" : "");
    else if (lag.why == LAG_FELL)
        snprintf(what, sizeof what, "son revenu d'un retard de %lu ms", (unsigned long)lag.held);
    else
        snprintf(what, sizeof what, "son suspendu %lu ms (%s)", (unsigned long)lag.held,
                 lag.why == LAG_PHONE ? "un téléphone se relie" : "pause de l'enceinte");
    if (spk_gap(lag.held > lag.max ? lag.held : lag.max, what) && (lag.why == LAG_LINK || lag.why == LAG_FELL)) {
        /* liaison agitée ? C'est le cinquième message en trente secondes. */
        bool many = lag.said_n == SPK_LATE_MANY - 1u && now - lag.said_at[0] < SPK_LATE_MANY_MS;
        if (lag.said_n == SPK_LATE_MANY - 1u)
            memmove(&lag.said_at[0], &lag.said_at[1], sizeof lag.said_at - sizeof lag.said_at[0]);
        else
            lag.said_n++;
        lag.said_at[lag.said_n - 1u] = now;
        if (many && !lag.busy) {
            lag.busy = true;
            if (lag.peak_now > lag.peak)
                lag.peak = lag.peak_now;
            ESP_LOGW(TAG, "enceinte : liaison radio agitée, seuls les retards de plus de %lu ms seront dits",
                     (unsigned long)(lag.peak + SPK_LATE_ROOM_MS));
        }
    }
    lag.owed = lag.on;
    lag.why = LAG_LINK;
    lag.since = now;
    lag.max = lag.air = lag.held = 0;
}

static void tx_timer_cb(btstack_timer_source_t *t)
{
    btstack_run_loop_set_timer(t, TX_TIMER_MS);
    btstack_run_loop_add_timer(t);
    uint32_t now = btstack_run_loop_get_time_ms(), dt = tx.last_ms ? now - tx.last_ms : TX_TIMER_MS;
    if (tx_hold_until) {
        if ((int32_t)(now - tx_hold_until) < 0) {
            tx.last_ms = now;       /* rien n'est dû à l'enceinte pendant ce temps */
            tx.samples_ready = 0;
            tx.frac = 0;
            return;
        }
        tx_hold_until = 0;
        arriving = HCI_CON_HANDLE_INVALID;
        dt = TX_TIMER_MS;
        /* Ce que l'anneau garde date d'avant la suspension : jeté. La radio le voit vide, et repart du son
         * qu'elle joue maintenant (btspk.c). */
        audio_flush(audio_spk);
        ESP_LOGI(TAG, "enceinte : le son reprend");
        lag_owe(now, tx_hold_since, LAG_PHONE);
    }
    tx.last_ms = now;
    uint32_t n = dt * 44100u + tx.frac;
    tx.samples_ready += n / 1000u;
    tx.frac = n % 1000u;
    /* L'enceinte ne suit plus (liaison radio encombrée) : au-delà d'une demi-seconde de retard,
     * on saute plutôt que de lui envoyer une rafale */
    if (tx.samples_ready > 22050u) {
        spk_late += tx.samples_ready - 22050u;
        tx.samples_ready = 22050u;
    }
    spk_late_watch(now);
    if (tx.ready_to_send)
        return;
    /* entre deux paquets : le débit qui convient à ce que la radio du module porte en ce moment */
    if (!tx.frames && spk_sbc.bp && spk_bitpool_wanted() != spk_sbc.bp && now - spk_sbc.changed_ms >= SPK_BITPOOL_HOLD_MS)
        spk_bitpool_set(spk_bitpool_wanted());
    fill_sbc();
    /* paquet plein : par sa taille, ou par son nombre de trames (il ne partait jamais dans ce second cas,
     * et le son s'arrêtait, quand l'enceinte accepte de longs paquets de trames courtes) */
    if (tx.frames && (tx.sbc_count + 1 + sbc_len > tx.max_payload || tx.frames == tx.per_packet)) {
        tx.ready_to_send = true;
        tx.asked_ms = now;
        a2dp_source_stream_endpoint_request_can_send_now(spk.cid, source_seid);
    }
}

/* `resumed` : le flux repart après une pause que l'enceinte a demandée, sans nouvelle connexion. La radio ne
 * mesurera pas d'elle-même : c'est à lui dire, et les cinq secondes du départ ne s'appliquent pas. */
static void tx_start(bool resumed)
{
    uint32_t now = btstack_run_loop_get_time_ms();
    btstack_run_loop_remove_timer(&tx.timer);
    memset(&tx, 0, sizeof tx);
    tx_hold_until = 0;
    memset(&air, 0, sizeof air);
    air.handle = HCI_CON_HANDLE_INVALID;
    if (resumed) {
        /* (l'ordinaire d'avant la pause vaut toujours ; seul le retard en cours est oublié) */
        lag.on = lag.calm = lag.owed = false;
        if (tx_paused)
            lag_owe(now, tx_paused_ms, LAG_PAUSE);
    } else {
        memset(&lag, 0, sizeof lag);
        lag.born = now;
        spk_started_ms = now;
        spk_gap_said = false;
        spk_gaps = 0;
    }
    tx.max_payload = btstack_min(a2dp_max_media_payload_size(spk.cid, source_seid), SBC_STORAGE - 1);
    /* Autant de trames par paquet au débit réduit qu'au plus haut : les paquets partent à la même cadence,
     * plus petits. Une enceinte qui règle son avance en nombre de paquets garde ainsi le même retard quand
     * le débit change (un téléphone se met à jouer, le Wi-Fi s'allume). */
    uint16_t full = sbc_frame_len(spk_sbc.blocks, spk_sbc.subbands, spk_sbc.mode, spk_sbc.max_bp);
    int n = full ? (tx.max_payload - 1) / full : 15;
    tx.per_packet = (uint8_t)(n < 1 ? 1 : n > 15 ? 15 : n);
    tx_paused = false;
    audio_flush(audio_spk);
    btstack_run_loop_set_timer_handler(&tx.timer, tx_timer_cb);
    btstack_run_loop_set_timer(&tx.timer, TX_TIMER_MS);
    btstack_run_loop_add_timer(&tx.timer);
}

static void tx_stop(void)
{
    btstack_run_loop_remove_timer(&tx.timer);
    tx.ready_to_send = false;
}

void bt_stats_log(void)
{
    static uint32_t out, silence, packets, late, starved;
    static bool warm;
    if (spk.state != SPK_STREAMING || !warm) {
        /* enceinte absente, ou reliée depuis moins de cinq secondes : le son de la radio met un
         * quart de seconde à arriver, ce silence-là n'est pas un défaut */
        warm = spk.state == SPK_STREAMING;
        out = spk_out_frames;
        silence = spk_silence;
        packets = spk_packets;
        late = spk_late;
        spk_wait_max = 0;
        spk_late_max = 0;
        starved = 0;
        return;
    }
    /* Au journal du poste seulement quand le son a manqué. Deux causes, que cette ligne départage : le
     * module garde 93 ms de son d'avance. Si la liaison radio avec l'enceinte a retenu le son plus longtemps
     * que cela (un paquet qui attend son tour, ou le son dû en retard : spk_late_watch), c'est elle (portée,
     * Wi-Fi au même moment) : tout est dû d'un coup à la reprise, et l'avance n'y suffit pas. Sinon c'est le son
     * de la radio qui n'est pas arrivé à temps. Les cinq premières fois, puis une fois par minute : le journal
     * ne s'en remplit pas. */
    uint32_t stall = spk_wait_max, waiting = tx.ready_to_send ? btstack_run_loop_get_time_ms() - tx.asked_ms : 0;
    uint32_t behind = spk_late_max;
    spk_wait_max = 0;
    spk_late_max = 0;
    if (waiting > stall)
        stall = waiting;        /* il attend encore */
    if (spk_silence != silence || spk_late != late) {
        if (starved < 5 || starved % 12 == 0)
            ESP_LOGW(TAG, "enceinte : en 5 s, %lu trames de silence, %lu sautées ; %s (un paquet a attendu %lu ms, son en retard de %lu ms au plus), tampon %lu",
                     (unsigned long)(spk_silence - silence), (unsigned long)(spk_late - late),
                     stall >= 80 || behind >= SPK_LATE_MS ? "liaison Bluetooth bloquée" : "son non reçu de la radio",
                     (unsigned long)stall, (unsigned long)behind, (unsigned long)audio_level(audio_spk));
        starved++;
    }
    TRACE_SERIE(TAG, "enceinte : %lu trames/s, %lu paquets en 5 s, dont silence %lu trames, sautées %lu, tampon %lu",
             (unsigned long)((spk_out_frames - out) / 5u), (unsigned long)(spk_packets - packets),
             (unsigned long)(spk_silence - silence), (unsigned long)(spk_late - late),
             (unsigned long)audio_level(audio_spk));
    out = spk_out_frames;
    silence = spk_silence;
    packets = spk_packets;
    late = spk_late;
}

/* ---------------------------------------------------------------- volume propre de l'enceinte */

static void spkvol_give_up(const char *why, unsigned code)
{
    spkvol.done = true;
    spkvol.sent = false;
    spkvol.level = BT_SPK_VOL_REFUSED;
    ESP_LOGI(TAG, "enceinte : son volume propre ne se règle pas d'ici (%s, 0x%02x)", why, code);
}

/* Dit à la radio le volume que l'enceinte a pris : son curseur descend alors plus bas pour elle */
static void spkvol_say(void)
{
    if (spkvol.level < 0 || spkvol.says >= SPK_VOL_SAYS)
        return;
    link_event("SPK VOL %d", spkvol.level);
    if (++spkvol.says < SPK_VOL_SAYS)
        spkvol_after(SPK_VOL_SAY_MS);
}

static void spkvol_cb(btstack_timer_source_t *t)
{
    (void)t;
    if (spk.state != SPK_STREAMING)
        return;
    if (spkvol.done) {
        spkvol_say();
        return;
    }
    if (spkvol.sent) {
        spkvol_give_up("pas de réponse", 0);
        return;
    }
    if (!spkvol.cid) {
        if (spkvol.asked)
            return;             /* en train de s'ouvrir : la suite viendra d'avrcp_handler */
        uint16_t cid = 0;
        bd_addr_copy(spkvol.addr, spk.id.addr);
        spkvol.asked = true;
        uint8_t s = avrcp_connect(spk.id.addr, &cid);
        if (s) {
            spkvol.asked = false;
            spkvol_give_up("commande impossible à ouvrir", s);
        }
        return;
    }
    uint8_t s = avrcp_controller_set_absolute_volume(spkvol.cid, SPK_VOL_MAX);
    if (!s) {
        spkvol.sent = true;
        spkvol_after(SPK_VOL_ANSWER_MS);
    } else if (++spkvol.tries < SPK_VOL_TRIES) {
        spkvol_after(SPK_VOL_RETRY_MS);
    } else {
        spkvol_give_up("demande refusée par la pile", s);
    }
}

static void spkvol_after(uint32_t ms)
{
    btstack_run_loop_remove_timer(&spkvol_timer);
    btstack_run_loop_set_timer_handler(&spkvol_timer, spkvol_cb);
    btstack_run_loop_set_timer(&spkvol_timer, ms);
    btstack_run_loop_add_timer(&spkvol_timer);
}

/* La liaison avec l'enceinte finit : sa commande aussi. Laissée ouverte, elle tiendrait à elle seule la
 * liaison radio, et l'enceinte resterait prise. Une ouverture encore en cours est refermée quand elle
 * aboutit (avrcp_handler). */
static void spkvol_reset(void)
{
    btstack_run_loop_remove_timer(&spkvol_timer);
    if (spkvol.cid)
        avrcp_disconnect(spkvol.cid);
    spkvol.cid = 0;
    spkvol.sent = spkvol.done = false;
    spkvol.tries = spkvol.says = 0;
    spkvol.level = BT_SPK_VOL_UNKNOWN;
}

/* Réponse de l'enceinte : le volume qu'elle a pris, ou son refus */
static void spkvol_answer(uint8_t ctype, uint8_t volume)
{
    if (!spkvol.sent)
        return;
    btstack_run_loop_remove_timer(&spkvol_timer);
    if (ctype != AVRCP_CTYPE_RESPONSE_ACCEPTED) {
        spkvol_give_up("refusé par l'enceinte", ctype);
        return;
    }
    spkvol.sent = false;
    spkvol.done = true;
    spkvol.level = (int8_t)(volume & 0x7F);
    ESP_LOGI(TAG, "enceinte : son volume propre est mis à %d/127", spkvol.level);
    spkvol_say();
}

void bt_speaker_gaps(uint32_t *silence, uint32_t *late)
{
    *silence = spk_silence;     /* (mots de 32 bits, écrits par la seule tâche Bluetooth) */
    *late = spk_late;
}

int bt_speaker_volume(void)
{
    return spk.state == SPK_STREAMING ? spkvol.level : BT_SPK_VOL_UNKNOWN;
}

/* ---------------------------------------------------------------- connexion à l'enceinte */

static void spk_timer_cb(btstack_timer_source_t *t)
{
    (void)t;
    if (!on)
        return;
    if (spk.cid) {
        spk_schedule(1000);   /* l'ancienne liaison n'est pas encore lâchée */
        return;
    }
    if (spk.pending) {
        spk_take_pending();
        return;
    }
    if (!spk.want || spk.state != SPK_IDLE)
        return;
    if (spk.tries >= SPK_TRIES && phone.playing) {
        spk_schedule(SPK_BG_RETRY_MS);   /* appeler l'enceinte ferait hoqueter le téléphone */
        return;
    }
    spk_connect(spk.tries < SPK_TRIES);
}

static void spk_schedule(uint32_t ms)
{
    btstack_run_loop_remove_timer(&spk_timer);
    btstack_run_loop_set_timer_handler(&spk_timer, spk_timer_cb);
    btstack_run_loop_set_timer(&spk_timer, ms);
    btstack_run_loop_add_timer(&spk_timer);
}

static void spk_watchdog_cb(btstack_timer_source_t *t)
{
    (void)t;
    if (spk.state == SPK_CONNECTING && spk.cid) {
        ESP_LOGW(TAG, "enceinte : pas de flux après %u s, on lâche", (unsigned)(spk_watch_ms / 1000u));
        if (!spk.last_status)
            spk.last_status = SPK_ERR_NO_STREAM;
        spk_drop();   /* la fin de liaison compte l'échec */
    }
}

static void spk_watch(uint32_t ms)
{
    spk_watch_ms = ms;
    btstack_run_loop_remove_timer(&spk_watchdog);
    btstack_run_loop_set_timer_handler(&spk_watchdog, spk_watchdog_cb);
    btstack_run_loop_set_timer(&spk_watchdog, ms);
    btstack_run_loop_add_timer(&spk_watchdog);
}

/* L'essai en cours ne peut plus aboutir : on lâche la liaison sans attendre le délai de garde, la
 * fin de liaison compte l'échec avec cette cause */
static void spk_give_up(uint8_t status)
{
    spk.last_status = status;
    spk_drop();
}

/* Le flux est ouvert : on demande à l'enceinte de le démarrer, une seule fois par essai (une
 * seconde demande serait refusée, et ce refus pris pour un échec) */
static void spk_start(void)
{
    if (spk.start_asked)
        return;
    spk.start_asked = true;
    a2dp_source_start_stream(spk.cid, source_seid);
}

/* BTstack garde par liaison la trace d'une découverte remise à plus tard (un seul appareil est
 * configuré à la fois), et ne l'efface pas quand l'appareil s'est configuré lui-même entre-temps.
 * Elle ressort plus tard, à la fin de la découverte d'un autre appareil, sur une liaison déjà
 * configurée : assertion de BTstack (a2dp.c, « sep_discovery_cid == 0 »), donc arrêt du modem. Vu
 * sur le banc (tests/btduo, « prise ») : téléphone relié, puis une enceinte qui annonce son
 * récepteur déjà pris. Une liaison configurée n'a plus rien à découvrir : on efface. */
static void forget_postponed_discovery(uint16_t cid)
{
    avdtp_connection_t *c = avdtp_get_connection_for_avdtp_cid(cid);
    if (c)
        c->a2dp_sink_config_process.discover_seps = c->a2dp_source_config_process.discover_seps = false;
}

/* La liaison de signalisation avec l'enceinte existe sans que nous l'ayons demandée : l'enceinte,
 * rallumée, a rappelé le poste. On la fait nôtre et on attend le flux : BTstack, ou l'enceinte,
 * mène la configuration, et « flux ouvert » nous arrive comme pour un appel du poste.
 * `check_ms` plus tard on regarde où en est la pile (spk_check_cb). */
static void spk_adopt(uint16_t cid, uint32_t check_ms)
{
    spk.cid = cid;
    spk.state = SPK_CONNECTING;
    spk.announce = true;
    spk.last_status = 0;
    spk.start_asked = false;
    ESP_LOGI(TAG, "l'enceinte %s est revenue d'elle-même", spk.id.name);
    link_event("SPK CONNECTING %s", addr_str(spk.id.addr));
    spk_watch(SPK_CONNECT_TIMEOUT_MS);
    btstack_run_loop_remove_timer(&spk_check);
    btstack_run_loop_set_timer_handler(&spk_check, spk_check_cb);
    btstack_run_loop_set_timer(&spk_check, check_ms);
    btstack_run_loop_add_timer(&spk_check);
}

/* Liaison ouverte par l'enceinte : la pile avance-t-elle ? */
static void spk_check_cb(btstack_timer_source_t *t)
{
    (void)t;
    avdtp_connection_t *c = spk.state == SPK_CONNECTING && spk.cid ? avdtp_get_connection_for_avdtp_cid(spk.cid) : NULL;
    if (!c)
        return;
    const a2dp_config_process_t *p = &c->a2dp_source_config_process;
    if (p->state == A2DP_STREAMING_OPENED) {
        spk_start();    /* flux ouvert avant que la liaison soit nôtre : son annonce nous a échappé */
    } else if (!p->outgoing_active && !p->stream_endpoint_configured && (p->state == A2DP_IDLE || p->state == A2DP_CONNECTED)) {
        /* Ni l'enceinte ni la pile n'ont rien configuré (la pile attendait un autre appareil, ou n'a
         * pas trouvé son compte) : on le demande, et un échec nous sera cette fois annoncé */
        uint16_t cid;
        uint8_t s = a2dp_source_establish_stream(spk.id.addr, &cid);
        if (s)
            spk_give_up(s);
    }
}

/* L'essai en cours n'a pas abouti */
static void spk_failed(uint8_t status)
{
    spk.state = SPK_IDLE;
    spk.last_status = status;
    btstack_run_loop_remove_timer(&spk_watchdog);
    btstack_run_loop_remove_timer(&spk_check);
    gap_set_class_of_device(COD_SPEAKER);
    /* L'enceinte a perdu notre clé d'appairage (remise à zéro, liste pleine chez elle) : avec la
     * nôtre, tous les essais échoueraient à jamais. On l'oublie, le prochain essai refait
     * l'appairage. Boîtier fermé, rien d'autre ne permettrait de la retrouver. */
    if (spk.want && (status == L2CAP_CONNECTION_PIN_OR_LINK_KEY_MISSING || status == ERROR_CODE_AUTHENTICATION_FAILURE ||
                     status == ERROR_CODE_PIN_OR_KEY_MISSING || status == L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_SECURITY)) {
        ESP_LOGW(TAG, "enceinte : clé d'appairage refusée (0x%02x), oubliée", status);
        gap_drop_link_key_for_bd_addr(spk.id.addr);
    }
    if (spk.pending) {
        spk_schedule(200);
        return;
    }
    if (!spk.want)
        return;
    ESP_LOGW(TAG, "enceinte %s injoignable (0x%02x), essai %d", spk.id.name, status, spk.tries + 1);
    if (++spk.tries < SPK_TRIES) {
        /* 4 s, puis 8 s : une enceinte qui vient de perdre le poste met un moment à le libérer */
        spk_schedule(SPK_RETRY_MS * (uint32_t)spk.tries);
        return;
    }
    if (spk.announce) {
        /* 0x67 : l'enceinte refuse faute de place, elle sert déjà un autre appareil. Sinon la cause
         * du dernier essai, en hexadécimal : la radio en fait une phrase (un module d'avant la
         * version 0.12.0 n'en donnait pas). */
        if (status == L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES)
            link_event("SPK FAIL BUSY");
        else
            link_event("SPK FAIL %02X", status);
        spk.announce = false;
        if (spk.known)
            link_event("SPK WAIT %s", addr_str(spk.id.addr));
    }
    if (!spk.known) {
        /* jamais reliée : on l'oublie */
        spk.want = false;
        return;
    }
    /* gardée : on la rappelle discrètement, la radio la montre « absente » */
    spk_schedule(SPK_BG_RETRY_MS);
}

static void spk_connect(bool announce)
{
    if (!on || spk.state != SPK_IDLE || spk.cid)
        return;
    /* L'enceinte a pu rappeler le poste pendant que l'ancienne liaison se défaisait : sa liaison
     * est là, sans maître. La rappeler serait refusé par la pile ; on prend celle qui existe. */
    avdtp_connection_t *c = avdtp_get_connection_for_bd_addr(spk.id.addr);
    if (c && c->state == AVDTP_SIGNALING_CONNECTION_OPENED) {
        spk_adopt(c->avdtp_cid, 1);
        return;
    }
    spk.announce = announce;
    spk.last_status = 0;    /* la cause d'un essai précédent ne vaut pas pour celui-ci */
    spk.start_asked = false;
    /* Avec deux liaisons audio, le poste doit être le maître des deux : esclave de l'une et maître
     * de l'autre, le contrôleur partage son temps entre deux horloges, et l'appel comme le son en
     * pâtissent. La pile d'Espressif fait de même dès qu'elle tient plusieurs liaisons audio
     * (BTA_DM_AVOID_SCATTER_A2DP, bta_av_switch_if_needed). Le téléphone qui appelle est maître
     * d'office ; le poste demande le rôle en l'acceptant (setup), mais le téléphone peut le lui
     * avoir refusé : on le redemande une fois, on laisse une seconde au changement, puis on appelle
     * l'enceinte, qui n'a pas le droit de prendre ce rôle. Sans téléphone, rien ne change.
     * Non essayé sur le poste. */
    gap_set_allow_role_switch(!phone.connected);
    if (phone.connected && !phone.role_asked && gap_get_role(phone.handle) == HCI_ROLE_SLAVE) {
        phone.role_asked = true;
        ESP_LOGI(TAG, "le poste est l'esclave du téléphone : rôle de maître demandé avant d'appeler l'enceinte");
        gap_request_role(phone.addr, HCI_ROLE_MASTER);
        spk_schedule(SPK_ROLE_WAIT_MS);     /* l'appel part ensuite, que le téléphone ait cédé le rôle ou non */
        return;
    }
    gap_set_class_of_device(COD_PHONE);
    uint16_t cid = 0;
    uint8_t s = a2dp_source_establish_stream(spk.id.addr, &cid);
    if (s) {
        ESP_LOGW(TAG, "enceinte : connexion impossible à lancer (0x%02x)", s);
        spk_failed(s);
        return;
    }
    spk.cid = cid;
    spk.state = SPK_CONNECTING;
    ESP_LOGI(TAG, "connexion à l'enceinte %s (%s), essai %d", addr_str(spk.id.addr), spk.id.name, spk.tries + 1);
    if (announce)
        link_event("SPK CONNECTING %s", addr_str(spk.id.addr));
    spk_watch(SPK_CONNECT_TIMEOUT_MS);
}

/* La liaison avec l'enceinte est tombée (ou a été lâchée) */
static void spk_released(void)
{
    bool was_streaming = spk.state == SPK_STREAMING, was_connecting = spk.state == SPK_CONNECTING;
    spk.cid = 0;
    tx_stop();
    spkvol_reset();
    btstack_run_loop_remove_timer(&spk_check);
    if (was_connecting) {
        spk_failed(spk.last_status ? spk.last_status : ERROR_CODE_CONNECTION_TIMEOUT);
        return;
    }
    spk.state = SPK_IDLE;
    gap_set_class_of_device(COD_SPEAKER);
    if (spk.pending) {
        spk_schedule(200);
        return;
    }
    if (was_streaming && spk.want) {
        /* éteinte ou hors de portée : on la rappelle, d'abord à voix haute */
        ESP_LOGW(TAG, "enceinte perdue");
        link_event("SPK LOST");
        spk.tries = 0;
        spk_schedule(SPK_RETRY_MS);
    }
}

static void source_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel;
    (void)size;
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META)
        return;
    bd_addr_t a;
    uint8_t s;
    switch (hci_event_a2dp_meta_get_subevent_code(packet)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, a);
        uint16_t cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
        s = a2dp_subevent_signaling_connection_established_get_status(packet);
        if (!s && spk.want && !bd_addr_cmp(a, spk.id.addr))
            spk.handle = a2dp_subevent_signaling_connection_established_get_con_handle(packet);
        if (cid == spk.cid && spk.state == SPK_CONNECTING) {
            if (s) {
                spk.cid = 0;   /* pas de liaison : pas de fin de liaison à attendre */
                spk_failed(s);
            }
        } else if (!s && spk.want && !spk.pending && spk.state == SPK_IDLE && !spk.cid && !bd_addr_cmp(a, spk.id.addr)) {
            /* L'enceinte, rallumée, rappelle le poste d'elle-même. Sa liaison devient la nôtre tout
             * de suite, pour que la suite (« flux ouvert ») nous soit comptée ; mais rien n'est
             * demandé à BTstack depuis ce rappel, il est au milieu de sa propre découverte.
             *
             * Jusqu'à la version 0.11.0 on rappelait l'enceinte 50 ms plus tard : la pile refusait
             * (liaison déjà là, découverte en cours), ouvrait le flux de son côté, et son annonce,
             * faite pour une liaison qui n'était pas la nôtre, était ignorée. L'enceinte se disait
             * reliée et ne recevait jamais de son ; l'appel suivant était refusé de même, sans fin.
             * Banc : tests/btduo, « revient ». */
            btstack_run_loop_remove_timer(&spk_timer);
            spk_adopt(cid, SPK_ADOPT_CHECK_MS);
        }
        break;
    }
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION: {
        if (a2dp_subevent_signaling_media_codec_sbc_configuration_get_local_seid(packet) != source_seid)
            break;
        avdtp_channel_mode_t cm =
            (avdtp_channel_mode_t)a2dp_subevent_signaling_media_codec_sbc_configuration_get_channel_mode(packet);
        btstack_sbc_channel_mode_t mode = cm == AVDTP_CHANNEL_MODE_JOINT_STEREO  ? SBC_CHANNEL_MODE_JOINT_STEREO
                                        : cm == AVDTP_CHANNEL_MODE_STEREO       ? SBC_CHANNEL_MODE_STEREO
                                        : cm == AVDTP_CHANNEL_MODE_DUAL_CHANNEL ? SBC_CHANNEL_MODE_DUAL_CHANNEL
                                                                                : SBC_CHANNEL_MODE_MONO;
        uint32_t rate = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
        uint8_t bp = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet);
        ESP_LOGI(TAG, "enceinte : SBC %" PRIu32 " Hz, mode %d, bitpool %u", rate, cm, bp);
        link_event("SPK CFG %" PRIu32 " bp=%u", rate, bp);
        forget_postponed_discovery(a2dp_subevent_signaling_media_codec_sbc_configuration_get_a2dp_cid(packet));
        spk_sbc.blocks = a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet);
        spk_sbc.subbands = a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet);
        spk_sbc.alloc = (btstack_sbc_allocation_method_t)(a2dp_subevent_signaling_media_codec_sbc_configuration_get_allocation_method(packet) - 1);
        spk_sbc.mode = mode;
        spk_sbc.rate = rate;
        spk_sbc.max_bp = bp;
        spk_sbc.min_bp = a2dp_subevent_signaling_media_codec_sbc_configuration_get_min_bitpool_value(packet);
        if (spk_sbc.min_bp > bp)
            spk_sbc.min_bp = bp;
        spk_sbc.bp = 0;         /* (premier réglage : rien à dire au journal) */
        enc = btstack_sbc_encoder_bluedroid_init_instance(&enc_ctx);
        spk_bitpool_set(spk_bitpool_wanted());
        break;
    }
    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        if (a2dp_subevent_stream_established_get_a2dp_cid(packet) != spk.cid || !spk.cid)
            break;
        s = a2dp_subevent_stream_established_get_status(packet);
        if (s) {
            /* (testé avant le numéro du point de flux : quand la découverte n'a trouvé aucun
             * récepteur libre, 0x39, BTstack annonce l'échec sans numéro, et il passait inaperçu
             * jusqu'au délai de garde) */
            ESP_LOGW(TAG, "enceinte : flux refusé (0x%02x)", s);
            if (spk.state == SPK_CONNECTING)
                spk_give_up(s);
            break;
        }
        if (a2dp_subevent_stream_established_get_local_seid(packet) != source_seid)
            break;
        spk_start();
        break;
    case A2DP_SUBEVENT_STREAM_STARTED:
        if (a2dp_subevent_stream_started_get_local_seid(packet) != source_seid || !enc)
            break;
        btstack_run_loop_remove_timer(&spk_watchdog);
        btstack_run_loop_remove_timer(&spk_check);
        gap_set_class_of_device(COD_SPEAKER);
        bool resumed = spk.state == SPK_STREAMING;
        if (!resumed) {
            spk.state = SPK_STREAMING;
            spk.tries = 0;
            spk.last_status = 0;
            if (!spk.known) {
                spk.known = true;
                spk_save(true);
            }
            ESP_LOGI(TAG, "enceinte %s reliée", spk.id.name);
            link_event("SPK ON %s", addr_str(spk.id.addr));
            link_event("SPK NAME %.36s", spk.id.name);
            spkvol_after(spkvol.cid ? SPK_VOL_RETRY_MS : SPK_VOL_DELAY_MS);
        }
        tx_start(resumed);
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        if (spk.state == SPK_STREAMING && enc && tx.ready_to_send)
            send_media();
        break;
    case A2DP_SUBEVENT_SIGNALING_DELAY_REPORT:
        /* L'enceinte dit le retard qu'elle met à jouer (toutes ne le font pas). Au journal seulement : c'est
         * sa part du retard à donner au haut-parleur du poste quand ils jouent ensemble (radio, duo.h), à
         * comparer à ce que mesure le micro du téléphone. */
        if (a2dp_subevent_signaling_delay_report_get_local_seid(packet) == source_seid)
            ESP_LOGI(TAG, "enceinte : retard annoncé %u,%u ms",
                     (unsigned)(a2dp_subevent_signaling_delay_report_get_delay_100us(packet) / 10u),
                     (unsigned)(a2dp_subevent_signaling_delay_report_get_delay_100us(packet) % 10u));
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        if (a2dp_subevent_stream_suspended_get_local_seid(packet) != source_seid)
            break;
        /* l'enceinte s'est mise en pause d'elle-même (sa touche) : la radio continue, on relance */
        tx_stop();
        tx_paused = true;
        tx_paused_ms = btstack_run_loop_get_time_ms();
        ESP_LOGI(TAG, "enceinte : pause demandée par l'enceinte, relance");
        a2dp_source_start_stream(spk.cid, source_seid);
        break;
    case A2DP_SUBEVENT_COMMAND_REJECTED: {
        uint8_t si = a2dp_subevent_command_rejected_get_signal_identifier(packet);
        ESP_LOGW(TAG, "enceinte : commande AVDTP 0x%02x refusée", si);
        /* Pendant la connexion, un refus arrête la pile là où elle en est : plus rien ne viendrait
         * d'elle avant le délai de garde, 25 s par essai. On note la cause et on n'attend plus que
         * quelques secondes : le temps, pour une enceinte qui refuse parce qu'elle configure
         * elle-même la liaison, d'ouvrir le flux (il nous est alors annoncé comme les autres). */
        if (spk.state == SPK_CONNECTING && spk.cid && a2dp_subevent_command_rejected_get_a2dp_cid(packet) == spk.cid) {
            spk.last_status = (uint8_t)(SPK_ERR_REJECTED | (si & 0x0F));
            spk_watch(SPK_REJECT_GRACE_MS);
        }
        break;
    }
    case A2DP_SUBEVENT_STREAM_RELEASED:
        if (a2dp_subevent_stream_released_get_local_seid(packet) != source_seid ||
            a2dp_subevent_stream_released_get_a2dp_cid(packet) != spk.cid)
            break;
        /* flux fermé, la signalisation peut rester : on lâche tout, la fin de liaison suit */
        tx_stop();
        spk_drop();
        break;
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        if (a2dp_subevent_signaling_connection_released_get_a2dp_cid(packet) != spk.cid || !spk.cid)
            break;
        spk_released();
        break;
    default:
        break;
    }
}

/* « SPK CONNECT <adresse> <nom> » */
static void cmd_spk_connect(const char *args)
{
    spk_id_t id = {0};
    char at[18];
    snprintf(at, sizeof at, "%.17s", args);
    if (!sscanf_bd_addr(at, id.addr)) {
        link_event("ERR adresse");
        return;
    }
    snprintf(id.name, sizeof id.name, "%s", strlen(args) > 18 ? args + 18 : "");
    /* La même enceinte qu'avant : la radio la redemande (« Réessayer », quand elle est gardée mais
     * absente : pendant que le téléphone joue, le modem ne la rappelle pas de lui-même). */
    bool same = spk.want && !bd_addr_cmp(id.addr, spk.id.addr);
    if (same && spk.state == SPK_STREAMING) {
        link_event("SPK ON %s", addr_str(spk.id.addr));   /* déjà reliée */
        link_event("SPK NAME %.36s", spk.id.name);
        return;
    }
    link_event("SPK CONNECTING %s", addr_str(id.addr));
    if (same && spk.state == SPK_CONNECTING) {
        spk.announce = true;    /* l'essai en cours est le bon : on le laisse aboutir, son échec sera dit */
        return;
    }
    if (spk.cid) {
        /* une autre enceinte (ou un essai) est en cours : on la lâche d'abord */
        spk.pending = true;
        spk.next = id;
        spk_drop();
        return;
    }
    /* redemandée, une enceinte gardée le reste, sous le nom entier qu'on lui connaît (celui de la
     * commande est coupé à la longueur d'un message) */
    bool keep = same && spk.known;
    if (keep)
        memcpy(id.name, spk.id.name, sizeof id.name);
    spk.id = id;
    spk.want = true;
    spk.known = keep;
    spk.tries = 0;
    btstack_run_loop_remove_timer(&spk_timer);   /* le rappel en attente n'a plus lieu d'être */
    spk_connect(true);
}

static void spk_take_pending(void)
{
    /* (la même enceinte redemandée pendant que sa liaison se défaisait : elle reste gardée) */
    bool keep = spk.want && spk.known && !bd_addr_cmp(spk.next.addr, spk.id.addr);
    if (keep)
        memcpy(spk.next.name, spk.id.name, sizeof spk.next.name);
    spk.pending = false;
    spk.id = spk.next;
    spk.want = true;
    spk.known = keep;
    spk.tries = 0;
    spk_connect(true);
}

/* ---------------------------------------------------------------- réception du téléphone */

/* PCM décodé : vers la radio */
static void on_pcm(int16_t *data, int num_frames, int num_channels, int sample_rate, void *ctx)
{
    (void)sample_rate;
    (void)ctx;
    if (num_channels == 2) {
        audio_write(audio_phone, (const uint8_t *)data, (uint32_t)num_frames * 4u);
        return;
    }
    /* mono : chaque échantillon des deux côtés */
    int16_t st[2 * 64];
    for (int i = 0; i < num_frames;) {
        int n = 0;
        for (; n < 64 && i < num_frames; n++, i++)
            st[2 * n] = st[2 * n + 1] = data[i];
        audio_write(audio_phone, (const uint8_t *)st, (uint32_t)n * 4u);
    }
}

/* Paquet média du téléphone : en-tête RTP (12 octets, plus les sources et l'extension
 * éventuelles), puis l'octet d'en-tête SBC, puis les trames SBC */
static void on_sink_media(uint8_t seid, uint8_t *packet, uint16_t size)
{
    if (seid != sink_seid || !dec || !phone.connected || size < 13)
        return;
    unsigned off = 12u + 4u * (packet[0] & 0x0Fu);
    if ((packet[0] & 0x10u) && off + 4u <= size)
        off += 4u + 4u * (((unsigned)packet[off + 2] << 8) | packet[off + 3]);
    off += 1u;
    if (off >= size)
        return;
    dec->decode_signed_16(&dec_ctx, 0, packet + off, (uint16_t)(size - off));
}

static void meta_send(char kind, char *cache, const uint8_t *v, int len)
{
    int n = utf8_cut(v, len, META_MAX);
    memcpy(cache, v, (size_t)n);
    cache[n] = 0;
    link_event("META %c %s", kind, cache);
}

static void meta_timer_cb(btstack_timer_source_t *t)
{
    (void)t;
    if (!phone.avrcp_cid)
        return;
    /* refusé si une autre requête AVRCP est en cours : on réessaie un peu plus tard */
    if (avrcp_controller_get_now_playing_info(phone.avrcp_cid) != ERROR_CODE_SUCCESS && ++meta_tries < 5) {
        btstack_run_loop_set_timer(&meta_timer, 300);
        btstack_run_loop_add_timer(&meta_timer);
    }
}

static void meta_ask(uint32_t ms)
{
    meta_tries = 0;
    btstack_run_loop_remove_timer(&meta_timer);
    btstack_run_loop_set_timer_handler(&meta_timer, meta_timer_cb);
    btstack_run_loop_set_timer(&meta_timer, ms);
    btstack_run_loop_add_timer(&meta_timer);
}

/* Le téléphone n'a pas ouvert AVRCP de lui-même : on le fait, pour le titre du morceau */
static void avrcp_timer_cb(btstack_timer_source_t *t)
{
    (void)t;
    if (phone.connected && !phone.avrcp_cid) {
        uint16_t cid;
        uint8_t s = avrcp_connect(phone.addr, &cid);
        ESP_LOGI(TAG, "AVRCP vers le téléphone : %s (0x%02x)", s ? "refusé" : "demandé", s);
    }
}

static void phone_gone(void)
{
    phone.connected = phone.playing = false;
    phone.a2dp_cid = 0;
    if (phone.avrcp_cid) {      /* sinon les touches piloteraient encore ce téléphone-là */
        avrcp_disconnect(phone.avrcp_cid);
        phone.avrcp_cid = 0;
    }
    phone.name[0] = phone.title[0] = phone.artist[0] = phone.album[0] = 0;
    btstack_run_loop_remove_timer(&avrcp_timer);
    btstack_run_loop_remove_timer(&meta_timer);
    gap_discoverable_control(1);   /* un autre téléphone peut venir */
    ESP_LOGI(TAG, "téléphone déconnecté");
    link_event("SINK OFF");
}

static void sink_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel;
    (void)size;
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META)
        return;
    bd_addr_t a;
    switch (hci_event_a2dp_meta_get_subevent_code(packet)) {
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
        if (a2dp_subevent_signaling_connection_established_get_status(packet))
            break;
        a2dp_subevent_signaling_connection_established_get_bd_addr(packet, a);
        uint16_t cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
        if (cid == spk.cid || (spk.want && !bd_addr_cmp(a, spk.id.addr)))
            break;   /* l'enceinte : affaire de l'émetteur */
        if (incoming_is_audio(a)) {
            /* Une enceinte qu'on a quittée et qui rappelle le poste. La laisser reliée occuperait
             * la seule voie d'émission, et l'enceinte choisie ne pourrait plus être jointe. */
            ESP_LOGI(TAG, "un appareil audio s'est connecté de lui-même : ce n'est pas un téléphone, renvoyé");
            a2dp_sink_disconnect(cid);
            break;
        }
        if (phone.connected && cid != phone.a2dp_cid) {
            /* Un seul téléphone à la fois : le premier reste, sans quoi son son serait jeté au
             * départ du second */
            ESP_LOGW(TAG, "second téléphone : refusé, le premier est toujours là");
            a2dp_sink_disconnect(cid);
            break;
        }
        phone.connected = true;
        phone.playing = false;
        phone.a2dp_cid = cid;
        phone.handle = a2dp_subevent_signaling_connection_established_get_con_handle(packet);
        phone.role_asked = false;
        bd_addr_copy(phone.addr, a);
        phone.name[0] = phone.title[0] = phone.artist[0] = phone.album[0] = 0;
        ESP_LOGI(TAG, "téléphone connecté");
        link_event("SINK ON %s", addr_str(a));
        if (tx_hold_until)
            tx_hold(PHONE_SETTLE_MS);       /* le son vers l'enceinte reprend dans un instant */
        gap_remote_name_request(a, 1, 0);
        /* un seul téléphone : on cesse d'être visible tant qu'il est là */
        gap_discoverable_control(0);
        btstack_run_loop_remove_timer(&avrcp_timer);
        btstack_run_loop_set_timer_handler(&avrcp_timer, avrcp_timer_cb);
        btstack_run_loop_set_timer(&avrcp_timer, AVRCP_CONNECT_DELAY_MS);
        btstack_run_loop_add_timer(&avrcp_timer);
        break;
    }
    case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION: {
        if (a2dp_subevent_signaling_media_codec_sbc_configuration_get_local_seid(packet) != sink_seid)
            break;
        uint32_t hz = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
        ESP_LOGI(TAG, "téléphone : SBC %" PRIu32 " Hz, bitpool %u", hz,
                 a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet));
        if (hz == 44100 || hz == 48000) {
            audio_set_rate(hz);
            link_event("SINK RATE %" PRIu32, hz);
        } else {
            link_event("ERR SINK frequence non geree");
        }
        dec = btstack_sbc_decoder_bluedroid_init_instance(&dec_ctx);
        dec->configure(&dec_ctx, SBC_MODE_STANDARD, on_pcm, NULL);
        forget_postponed_discovery(a2dp_subevent_signaling_media_codec_sbc_configuration_get_a2dp_cid(packet));
        break;
    }
    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        if (a2dp_subevent_stream_established_get_local_seid(packet) != sink_seid)
            break;
        a2dp_subevent_stream_established_get_bd_addr(packet, a);
        if (spk.want && !bd_addr_cmp(a, spk.id.addr))
            ESP_LOGW(TAG, "l'enceinte a ouvert notre récepteur (elle se croit en paire stéréo)");
        break;
    case A2DP_SUBEVENT_STREAM_STARTED:
        if (a2dp_subevent_stream_started_get_local_seid(packet) != sink_seid || !phone.connected)
            break;
        phone.playing = true;
        ESP_LOGI(TAG, "téléphone : lecture");
        link_event("SINK PLAY");
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
    case A2DP_SUBEVENT_STREAM_RELEASED: {
        uint8_t seid = hci_event_a2dp_meta_get_subevent_code(packet) == A2DP_SUBEVENT_STREAM_SUSPENDED
                           ? a2dp_subevent_stream_suspended_get_local_seid(packet)
                           : a2dp_subevent_stream_released_get_local_seid(packet);
        if (seid != sink_seid || !phone.connected || !phone.playing)
            break;
        phone.playing = false;
        ESP_LOGI(TAG, "téléphone : pause");
        link_event("SINK PAUSE");
        break;
    }
    case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED:
        if (phone.connected && a2dp_subevent_signaling_connection_released_get_a2dp_cid(packet) == phone.a2dp_cid)
            phone_gone();
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- AVRCP */

static void avrcp_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel;
    (void)size;
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META)
        return;
    bd_addr_t a;
    switch (packet[2]) {
    case AVRCP_SUBEVENT_CONNECTION_ESTABLISHED: {
        uint8_t s = avrcp_subevent_connection_established_get_status(packet);
        avrcp_subevent_connection_established_get_bd_addr(packet, a);
        uint16_t cid = avrcp_subevent_connection_established_get_avrcp_cid(packet);
        /* L'enceinte : ouverte par elle, avant ou après le flux, ou par le poste pour régler son volume */
        bool ours = spkvol.asked && !bd_addr_cmp(a, spkvol.addr), speaker = spk.want && !bd_addr_cmp(a, spk.id.addr);
        if (ours)
            spkvol.asked = false;
        if (speaker && !(ours && spk.state == SPK_IDLE)) {
            if (!s) {
                spkvol.cid = cid;
                if (spk.state == SPK_STREAMING && !spkvol.done)
                    spkvol_after(SPK_VOL_RETRY_MS);
            } else if (ours && spk.state == SPK_STREAMING && !spkvol.done) {
                spkvol_give_up("elle n'a pas cette commande", s);
            }
            break;
        }
        if (ours) {
            if (!s)
                avrcp_disconnect(cid);  /* l'enceinte a été quittée entre-temps */
            if (spk.state == SPK_STREAMING && !spkvol.done)
                spkvol_after(SPK_VOL_RETRY_MS);     /* pour une autre, qui attendait son tour */
            break;
        }
        if (s || !phone.connected || bd_addr_cmp(a, phone.addr))
            break;
        phone.avrcp_cid = cid;
        ESP_LOGI(TAG, "AVRCP avec le téléphone");
        avrcp_controller_get_supported_events(cid);
        break;
    }
    case AVRCP_SUBEVENT_CONNECTION_RELEASED:
        if (avrcp_subevent_connection_released_get_avrcp_cid(packet) == phone.avrcp_cid)
            phone.avrcp_cid = 0;
        if (avrcp_subevent_connection_released_get_avrcp_cid(packet) == spkvol.cid)
            spkvol.cid = 0;
        break;
    default:
        break;
    }
}

static void avrcp_ct_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel;
    (void)size;
    if (type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META)
        return;
    /* tous les sous-événements AVRCP commencent par le numéro de liaison */
    uint16_t cid = little_endian_read_16(packet, 3);
    if (cid && cid == spkvol.cid && packet[2] == AVRCP_SUBEVENT_SET_ABSOLUTE_VOLUME_RESPONSE)
        spkvol_answer(avrcp_subevent_set_absolute_volume_response_get_command_type(packet),
                      avrcp_subevent_set_absolute_volume_response_get_absolute_volume(packet));
    if (!cid || cid != phone.avrcp_cid)
        return;
    switch (packet[2]) {
    case AVRCP_SUBEVENT_GET_CAPABILITY_EVENT_ID_DONE:
        /* Les notifications de BTstack se réinscrivent d'elles-mêmes */
        avrcp_controller_enable_notification(cid, AVRCP_NOTIFICATION_EVENT_PLAYBACK_STATUS_CHANGED);
        avrcp_controller_enable_notification(cid, AVRCP_NOTIFICATION_EVENT_TRACK_CHANGED);
        meta_ask(500);
        break;
    case AVRCP_SUBEVENT_NOTIFICATION_PLAYBACK_STATUS_CHANGED:
        link_event(avrcp_subevent_notification_playback_status_changed_get_play_status(packet) == AVRCP_PLAYBACK_STATUS_PLAYING
                       ? "META STATE PLAY"
                       : "META STATE PAUSE");
        break;
    case AVRCP_SUBEVENT_NOTIFICATION_TRACK_CHANGED:
        meta_ask(100);
        break;
    case AVRCP_SUBEVENT_NOW_PLAYING_TITLE_INFO:
        meta_send('T', phone.title, avrcp_subevent_now_playing_title_info_get_value(packet),
                  avrcp_subevent_now_playing_title_info_get_value_len(packet));
        break;
    case AVRCP_SUBEVENT_NOW_PLAYING_ARTIST_INFO:
        meta_send('A', phone.artist, avrcp_subevent_now_playing_artist_info_get_value(packet),
                  avrcp_subevent_now_playing_artist_info_get_value_len(packet));
        break;
    case AVRCP_SUBEVENT_NOW_PLAYING_ALBUM_INFO:
        meta_send('B', phone.album, avrcp_subevent_now_playing_album_info_get_value(packet),
                  avrcp_subevent_now_playing_album_info_get_value_len(packet));
        break;
    default:
        break;
    }
}

/* Cible AVRCP : rien à faire (voir setup()) */
static void avrcp_tg_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)type;
    (void)channel;
    (void)packet;
    (void)size;
}

/* ---------------------------------------------------------------- GAP, appairage, recherche */

static void report_mode(void)
{
    /* La radio redemande l'état quand la liaison se rétablit (elle a pu redémarrer) */
    link_event("MODE DUAL");
    if (spk.want && (spk.state != SPK_IDLE || spk.known)) {
        link_event(spk.state == SPK_STREAMING    ? "SPK ON %s"
                   : spk.state == SPK_CONNECTING ? "SPK CONNECTING %s"
                                                 : "SPK WAIT %s",
                   addr_str(spk.id.addr));
        link_event("SPK NAME %.36s", spk.id.name);
        if (bt_speaker_volume() >= 0)
            link_event("SPK VOL %d", spkvol.level);
    } else {
        link_event("SPK OFF");
    }
    if (phone.connected) {
        link_event("SINK ON %s", addr_str(phone.addr));
        if (phone.name[0])
            link_event("SINK NAME %.36s", phone.name);
        if (phone.title[0])
            link_event("META T %s", phone.title);
        if (phone.artist[0])
            link_event("META A %s", phone.artist);
        if (phone.album[0])
            link_event("META B %s", phone.album);
        link_event(phone.playing ? "SINK PLAY" : "SINK PAUSE");
    } else {
        link_event("SINK OFF");
    }
}

static void hci_handler(uint8_t type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel;
    (void)size;
    if (type != HCI_EVENT_PACKET)
        return;
    bd_addr_t a;
    switch (hci_event_packet_get_type(packet)) {
    case HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS:
        /* paquets que le contrôleur a fait passer, par liaison (la pile a déjà mis ses comptes à jour) */
        for (unsigned i = 0; size >= 3u && i < packet[2] && 7u + 4u * i <= size; i++)
            air_done(little_endian_read_16(packet, 3 + 4 * (int)i) & 0x0fffu, little_endian_read_16(packet, 5 + 4 * (int)i));
        break;
    case BTSTACK_EVENT_STATE:
        if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING && !on) {
            on = true;
            gap_local_bd_addr(a);
            ESP_LOGI(TAG, "Bluetooth en marche, adresse %s, nom « %s »", addr_str(a), CONFIG_BTLINK_DEVICE_NAME);
            memoire_note(MEMOIRE_BT);
            link_event("BT ON %s", CONFIG_BTLINK_DEVICE_NAME);
            report_mode();
            spk.tries = 0;
            if (spk.want)
                spk_schedule(500);
        } else if (btstack_event_state_get_state(packet) == HCI_STATE_OFF && on) {
            on = false;
            scanning = false;
            tx_stop();
            btstack_run_loop_remove_timer(&spk_watchdog);
            btstack_run_loop_remove_timer(&spk_check);
            spkvol.cid = 0;     /* la pile a tout coupé : plus rien à refermer */
            spkvol.asked = false;
            spkvol_reset();
            if (spk.state != SPK_IDLE)
                link_event("SPK OFF");   /* l'enceinte reste choisie : rappelée au prochain « BT ON » */
            spk.state = SPK_IDLE;
            spk.cid = 0;
            if (phone.connected)
                link_event("SINK OFF");
            phone.connected = phone.playing = false;
            phone.a2dp_cid = phone.avrcp_cid = 0;
            link_event("BT OFF");
        }
        break;
    case HCI_EVENT_CONNECTION_REQUEST: {
        hci_event_connection_request_get_bd_addr(packet, a);
        uint32_t cod = hci_event_connection_request_get_class_of_device(packet);
        incoming_note(a, cod);
        /* ni l'enceinte qui rappelle, ni un autre appareil audio : un téléphone */
        bool phone_calls = !phone.connected && !(spk.want && !bd_addr_cmp(a, spk.id.addr)) && ((cod >> 8) & 0x1F) != 0x04;
        if (phone_calls && spk.state == SPK_STREAMING) {
            ESP_LOGI(TAG, "un téléphone appelle (%s) : son vers l'enceinte suspendu le temps qu'il se relie", addr_str(a));
            tx_hold(PHONE_SETUP_MS);
        } else {
            ESP_LOGI(TAG, "appel entrant de %s (classe %06" PRIx32 ")", addr_str(a), cod);
        }
        break;
    }
    case HCI_EVENT_CONNECTION_COMPLETE:
        /* le téléphone qui arrivait pendant que l'enceinte joue : relié, ou manqué */
        if (tx_hold_until && !phone.connected) {
            hci_event_connection_complete_get_bd_addr(packet, a);
            if (spk.want && !bd_addr_cmp(a, spk.id.addr))
                break;
            if (hci_event_connection_complete_get_status(packet)) {
                ESP_LOGW(TAG, "liaison avec le téléphone manquée (0x%02x)", hci_event_connection_complete_get_status(packet));
                tx_hold(0);
            } else {
                arriving = hci_event_connection_complete_get_connection_handle(packet);
            }
        }
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        if (spk.handle != HCI_CON_HANDLE_INVALID && hci_event_disconnection_complete_get_connection_handle(packet) == spk.handle) {
            uint8_t why = hci_event_disconnection_complete_get_reason(packet);
            spk.handle = HCI_CON_HANDLE_INVALID;
            ESP_LOGI(TAG, "liaison avec l'enceinte finie, cause 0x%02x (%s)", why,
                     why == ERROR_CODE_CONNECTION_TIMEOUT ? "plus de réponse : portée, ou brouillage"
                     : why == ERROR_CODE_REMOTE_USER_TERMINATED_CONNECTION ? "l'enceinte a raccroché"
                     : why == ERROR_CODE_REMOTE_DEVICE_TERMINATED_CONNECTION_DUE_TO_POWER_OFF ? "l'enceinte s'éteint"
                     : why == ERROR_CODE_CONNECTION_TERMINATED_BY_LOCAL_HOST ? "le poste a raccroché" : "autre");
        }
        if (tx_hold_until && !phone.connected && arriving != HCI_CON_HANDLE_INVALID &&
            hci_event_disconnection_complete_get_connection_handle(packet) == arriving) {
            ESP_LOGW(TAG, "le téléphone est reparti avant d'être relié (cause 0x%02x)",
                     hci_event_disconnection_complete_get_reason(packet));
            tx_hold(0);
        }
        break;
    case HCI_EVENT_ROLE_CHANGE:
        hci_event_role_change_get_bd_addr(packet, a);
        ESP_LOGI(TAG, "rôle face à %s : %s%s", addr_str(a), hci_event_role_change_get_role(packet) ? "esclave" : "maître",
                 hci_event_role_change_get_status(packet) ? " (changement refusé)" : "");
        break;
    case HCI_EVENT_PIN_CODE_REQUEST:
        /* vieux appareils : code fixe */
        hci_event_pin_code_request_get_bd_addr(packet, a);
        gap_pin_code_response(a, "0000");
        break;
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
        /* pas d'écran pour montrer le code : on accepte */
        hci_event_user_confirmation_request_get_bd_addr(packet, a);
        gap_ssp_confirmation_response(a);
        break;
    case HCI_EVENT_SIMPLE_PAIRING_COMPLETE:
        if (hci_event_simple_pairing_complete_get_status(packet)) {
            ESP_LOGW(TAG, "appairage refusé (0x%02x)", hci_event_simple_pairing_complete_get_status(packet));
            link_event("ERR PAIR %d", hci_event_simple_pairing_complete_get_status(packet));
        } else {
            ESP_LOGI(TAG, "appairage réussi");
        }
        break;
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE:
        hci_event_remote_name_request_complete_get_bd_addr(packet, a);
        if (!hci_event_remote_name_request_complete_get_status(packet) && phone.connected && !bd_addr_cmp(a, phone.addr)) {
            snprintf(phone.name, sizeof phone.name, "%.36s", hci_event_remote_name_request_complete_get_remote_name(packet));
            link_event("SINK NAME %s", phone.name);
        }
        break;
    case GAP_EVENT_INQUIRY_RESULT: {
        /* Un appareil trouvé : on ne garde que les appareils audio (casques, enceintes) */
        uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
        if (((cod >> 8) & 0x1F) != 0x04)
            break;
        gap_event_inquiry_result_get_bd_addr(packet, a);
        int rssi = gap_event_inquiry_result_get_rssi_available(packet) ? gap_event_inquiry_result_get_rssi(packet) : -99;
        char name[20] = "";
        if (gap_event_inquiry_result_get_name_available(packet)) {
            int n = utf8_cut(gap_event_inquiry_result_get_name(packet), gap_event_inquiry_result_get_name_len(packet),
                             (int)sizeof name - 1);
            memcpy(name, gap_event_inquiry_result_get_name(packet), (size_t)n);
            name[n] = 0;
        }
        link_event("FOUND %s %d %s", addr_str(a), rssi, name);
        break;
    }
    case GAP_EVENT_INQUIRY_COMPLETE:
        /* Une recherche dure une dizaine de secondes : on la relance tant qu'elle est demandée, deux
         * minutes au plus. Un « SCAN OFF » perdu ne laisse pas la radio chercher sans fin. */
        if (scanning && (int32_t)(scan_until - btstack_run_loop_get_time_ms()) > 0) {
            gap_inquiry_start(8);
        } else if (scanning) {
            scanning = false;
            link_event("SCAN OFF");
        }
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- commandes de la radio */

static void stat_event(void)
{
    /* g : demandes d'un appareil qui visaient le point de flux de l'autre (avdtp_garde.c) */
    link_event("STAT bt=%d spk=%d tel=%d scan=%d tas=%u g=%u", on, (int)spk.state, phone.connected, scanning,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT), avdtp_garde_count());
}

/* Dans la tâche de BTstack */
static void run_command(const char *cmd)
{
    if (!strcmp(cmd, "BT ON")) {
        if (on) {
            link_event("BT ON %s", CONFIG_BTLINK_DEVICE_NAME);
            report_mode();
        } else {
            hci_power_control(HCI_POWER_ON);   /* « BT ON » suivra quand la pile sera prête */
        }
    } else if (!strcmp(cmd, "BT OFF")) {
        if (on)
            hci_power_control(HCI_POWER_OFF);
        else
            link_event("BT OFF");
    } else if (!on) {
        if (!strcmp(cmd, "MODE"))
            link_event("MODE OFF");
        else if (!strcmp(cmd, "STAT"))
            stat_event();
        else if (!strcmp(cmd, "SCAN OFF"))
            link_event("SCAN OFF");
        else
            link_event("ERR Bluetooth coupe");
    } else if (!strcmp(cmd, "MODE")) {
        report_mode();
    } else if (!strncmp(cmd, "SPK CONNECT ", 12)) {
        cmd_spk_connect(cmd + 12);
    } else if (!strcmp(cmd, "SPK OFF")) {
        /* l'enceinte est oubliée, sa clé d'appairage aussi ; le son revient au haut-parleur du poste */
        if (spk.want || spk.known)
            gap_drop_link_key_for_bd_addr(spk.id.addr);
        spk.want = spk.known = spk.pending = false;
        btstack_run_loop_remove_timer(&spk_timer);
        spk_save(false);
        link_event("SPK OFF");
        spk_drop();
    } else if (!strcmp(cmd, "SINK DISCONNECT")) {
        /* l'utilisateur revient à la radio : on lâche le téléphone */
        if (phone.connected && phone.a2dp_cid)
            a2dp_sink_disconnect(phone.a2dp_cid);
        else
            link_event("SINK OFF");
    } else if (!strncmp(cmd, "AVRC ", 5)) {
        /* commande du lecteur du téléphone : AVRC PLAY | PAUSE | NEXT | PREV */
        const char *k = cmd + 5;
        uint16_t c = phone.avrcp_cid;
        uint8_t s = !c                    ? ERROR_CODE_COMMAND_DISALLOWED
                    : !strcmp(k, "PLAY")  ? avrcp_controller_play(c)
                    : !strcmp(k, "PAUSE") ? avrcp_controller_pause(c)
                    : !strcmp(k, "NEXT")  ? avrcp_controller_forward(c)
                    : !strcmp(k, "PREV")  ? avrcp_controller_backward(c)
                                          : ERROR_CODE_UNKNOWN_HCI_COMMAND;
        if (s)
            link_event("ERR AVRC %02x", s);
    } else if (!strcmp(cmd, "SCAN ON")) {
        scanning = true;
        scan_until = btstack_run_loop_get_time_ms() + SCAN_MAX_MS;
        int e = gap_inquiry_start(8);
        link_event(e ? "ERR SCAN %d" : "SCAN ON", e);
    } else if (!strcmp(cmd, "SCAN OFF")) {
        if (scanning)
            gap_inquiry_stop();
        scanning = false;
        link_event("SCAN OFF");
    } else if (!strcmp(cmd, "STAT")) {
        stat_event();
    }
}

static void cmd_cb(void *ctx)
{
    (void)ctx;
    char m[BL_MSG_MAX + 1];
    while (xQueueReceive(cmd_q, m, 0) == pdTRUE)
        run_command(m);
}

/* ---------------------------------------------------------------- mise en route */

static void setup(void)
{
    spk_load();
    l2cap_init();
    sdp_init();

    /* Récepteur : le téléphone */
    a2dp_sink_init();
    a2dp_sink_register_packet_handler(sink_handler);
    a2dp_sink_register_media_handler(on_sink_media);
    avdtp_stream_endpoint_t *ep = a2dp_sink_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, sink_caps, sizeof sink_caps,
                                                                   sink_config, sizeof sink_config);
    btstack_assert(ep != NULL);
    sink_seid = avdtp_local_seid(ep);
    a2dp_sink_create_sdp_record(sdp_sink, sdp_create_service_record_handle(), AVDTP_SINK_FEATURE_MASK_SPEAKER, NULL, NULL);
    sdp_register_service(sdp_sink);

    /* Émetteur : l'enceinte, en SBC 44,1 kHz stéréo conjointe comme les téléphones */
    a2dp_source_init();
    a2dp_source_register_packet_handler(source_handler);
    source_ep = a2dp_source_create_stream_endpoint(AVDTP_AUDIO, AVDTP_CODEC_SBC, source_caps, sizeof source_caps,
                                                   source_config, sizeof source_config);
    btstack_assert(source_ep != NULL);
    avdtp_set_preferred_sampling_frequency(source_ep, 44100);
    avdtp_set_preferred_channel_mode(source_ep, AVDTP_SBC_JOINT_STEREO);
    source_seid = avdtp_local_seid(source_ep);
    avdtp_source_register_delay_reporting_category(source_seid);
    a2dp_source_create_sdp_record(sdp_source, sdp_create_service_record_handle(), AVDTP_SOURCE_FEATURE_MASK_PLAYER, NULL, NULL);
    sdp_register_service(sdp_source);

    /* AVRCP : contrôleur (titre du morceau, lecture, pause). BTstack exige aussi le rôle de
     * cible (sinon assertion à la première connexion AVRCP, vue le 8/12) : initialisé mais ni
     * annoncé (pas d'enregistrement SDP) ni pourvu d'événements. Le téléphone garde donc la main
     * sur le volume et l'applique lui-même au son. */
    avrcp_init();
    avrcp_register_packet_handler(avrcp_handler);
    avrcp_controller_init();
    avrcp_controller_register_packet_handler(avrcp_ct_handler);
    avrcp_target_init();
    avrcp_target_register_packet_handler(avrcp_tg_handler);
    avrcp_controller_create_sdp_record(sdp_avrcp_ct, sdp_create_service_record_handle(),
                                       1 << AVRCP_CONTROLLER_SUPPORTED_FEATURE_CATEGORY_PLAYER_OR_RECORDER, NULL, NULL);
    sdp_register_service(sdp_avrcp_ct);

    /* GAP : visible et joignable, appairage simple sans code (le poste n'affiche pas de code) */
    hci_reg.callback = hci_handler;
    hci_add_event_handler(&hci_reg);
    hci_set_master_slave_policy(0);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);
    gap_set_local_name(CONFIG_BTLINK_DEVICE_NAME);
    gap_set_class_of_device(COD_SPEAKER);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_set_page_timeout(0x2000);   /* 5,12 s : une enceinte éteinte n'occupe pas la radio longtemps */
    gap_discoverable_control(1);
    gap_connectable_control(1);
}

static void bt_task(void *arg)
{
    (void)arg;
    btstack_init();
    /* traces d'erreur de BTstack sur la console, sans le détail des paquets */
    hci_dump_init(hci_dump_embedded_stdout_get_instance());
    hci_dump_enable_packet_log(false);
    setup();
    hci_power_control(HCI_POWER_ON);
    /* Commandes arrivées pendant la mise en route : bt_command() ne pouvait pas encore réveiller
     * la boucle. L'ordre (drapeau, puis file) garantit qu'aucune n'est oubliée. */
    loop_ready = true;
    if (uxQueueMessagesWaiting(cmd_q))
        btstack_run_loop_execute_on_main_thread(&cmd_reg);
    btstack_run_loop_execute();
}

bool bt_is_on(void)
{
    return on;
}

bool bt_started(void)
{
    return task != NULL;
}

bool bt_speaker_streaming(void)
{
    return spk.state == SPK_STREAMING;
}

bool bt_audio_active(void)
{
    return spk.state == SPK_STREAMING || (phone.connected && phone.playing);
}

bool bt_phone_playing(void)
{
    return phone.connected && phone.playing;
}

void bt_radio_shared(bool wifi_on)
{
    wifi_shares = wifi_on;
}

bool bt_command(const char *cmd)
{
    static const char *const exact[] = {"BT ON", "BT OFF", "MODE", "SPK OFF", "SINK DISCONNECT", "SCAN ON", "SCAN OFF", "STAT"};
    bool known = !strncmp(cmd, "SPK CONNECT ", 12) || !strncmp(cmd, "AVRC ", 5);
    for (unsigned i = 0; i < sizeof exact / sizeof exact[0] && !known; i++)
        known = !strcmp(cmd, exact[i]);
    if (!strcmp(cmd, "PING")) {
        link_event("PONG");
        return true;
    }
    if (!known) {
        ESP_LOGW(TAG, "commande inconnue : %s", cmd);
        return false;
    }
    if (!task) {
        /* Bluetooth jamais démarré */
        if (!strcmp(cmd, "BT ON")) {
            cmd_q = xQueueCreate(8, BL_MSG_MAX + 1);
            xTaskCreatePinnedToCore(bt_task, "btstack", 8192, NULL, 20, &task, 0);
        } else if (!strcmp(cmd, "BT OFF")) {
            link_event("BT OFF");
        } else if (!strcmp(cmd, "MODE")) {
            link_event("MODE OFF");
        } else if (!strcmp(cmd, "STAT")) {
            link_event("STAT bt=0 tas=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT));
        } else {
            link_event("ERR Bluetooth coupe");
        }
        return true;
    }
    char m[BL_MSG_MAX + 1] = {0};
    snprintf(m, sizeof m, "%s", cmd);
    if (xQueueSend(cmd_q, m, 0) != pdTRUE) {
        link_event("ERR commandes en attente");
        return true;
    }
    if (loop_ready)
        btstack_run_loop_execute_on_main_thread(&cmd_reg);
    return true;
}
