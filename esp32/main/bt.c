#include "bt.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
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
#include "nvs.h"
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
#define TX_TIMER_MS 10
#define SBC_STORAGE 1030
#define AVRCP_CONNECT_DELAY_MS 2000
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
} spk;

static btstack_timer_source_t spk_timer, spk_watchdog;
static const btstack_sbc_encoder_t *enc;
static btstack_sbc_encoder_bluedroid_t enc_ctx;
static struct {
    btstack_timer_source_t timer;
    uint32_t last_ms, frac;
    uint32_t samples_ready;
    int max_payload;
    uint8_t sbc[SBC_STORAGE];
    uint16_t sbc_count;
    bool ready_to_send;
    uint32_t rtp_ts;
} tx;
static volatile uint32_t spk_out_frames, spk_silence, spk_packets, spk_late;

static void spk_connect(bool announce);
static void spk_schedule(uint32_t ms);
static void spk_released(void);
static void spk_take_pending(void);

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
    int frame_bytes = enc->sbc_buffer_length(&enc_ctx);
    uint8_t n_frames = (uint8_t)(tx.sbc_count / frame_bytes);
    tx.sbc[0] = n_frames;   /* en-tête SBC du paquet A2DP : nombre de trames */
    a2dp_source_stream_send_media_payload_rtp(spk.cid, source_seid, 0, tx.rtp_ts, tx.sbc, tx.sbc_count + 1);
    tx.rtp_ts += n_frames * enc->num_audio_frames(&enc_ctx);
    tx.sbc_count = 0;
    tx.ready_to_send = false;
    spk_packets++;
}

/* Encode ce qui est dû, un paquet au plus : le son de la radio, du silence s'il manque */
static void fill_sbc(void)
{
    unsigned per = enc->num_audio_frames(&enc_ctx);
    uint16_t len = enc->sbc_buffer_length(&enc_ctx);
    /* 15 trames au plus par paquet : leur nombre tient sur 4 bits dans l'en-tête */
    while (tx.samples_ready >= per && (tx.max_payload - 1 - tx.sbc_count) >= len && tx.sbc_count / len < 15) {
        int16_t pcm[16 * 8 * 2];   /* 128 trames stéréo au plus (16 blocs × 8 sous-bandes) */
        uint32_t got = audio_read(audio_spk, (uint8_t *)pcm, per);
        if (got < per) {
            memset(pcm + 2 * got, 0, (per - got) * 4u);
            spk_silence += per - got;
        }
        spk_out_frames += per;
        enc->encode_signed_16(&enc_ctx, pcm, &tx.sbc[1 + tx.sbc_count]);
        tx.sbc_count += len;
        tx.samples_ready -= per;
    }
}

static void tx_timer_cb(btstack_timer_source_t *t)
{
    btstack_run_loop_set_timer(t, TX_TIMER_MS);
    btstack_run_loop_add_timer(t);
    uint32_t now = btstack_run_loop_get_time_ms(), dt = tx.last_ms ? now - tx.last_ms : TX_TIMER_MS;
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
    if (tx.ready_to_send)
        return;
    fill_sbc();
    if (tx.sbc_count + 1 + enc->sbc_buffer_length(&enc_ctx) > tx.max_payload) {
        tx.ready_to_send = true;
        a2dp_source_stream_endpoint_request_can_send_now(spk.cid, source_seid);
    }
}

static void tx_start(void)
{
    btstack_run_loop_remove_timer(&tx.timer);
    memset(&tx, 0, sizeof tx);
    tx.max_payload = btstack_min(a2dp_max_media_payload_size(spk.cid, source_seid), SBC_STORAGE - 1);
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
    static uint32_t out, silence, packets, late;
    if (spk.state != SPK_STREAMING) {
        out = spk_out_frames;
        silence = spk_silence;
        packets = spk_packets;
        late = spk_late;
        return;
    }
    ESP_LOGI(TAG, "enceinte : %lu trames/s, %lu paquets en 5 s, dont silence %lu trames, sautées %lu, tampon %lu",
             (unsigned long)((spk_out_frames - out) / 5u), (unsigned long)(spk_packets - packets),
             (unsigned long)(spk_silence - silence), (unsigned long)(spk_late - late),
             (unsigned long)audio_level(audio_spk));
    out = spk_out_frames;
    silence = spk_silence;
    packets = spk_packets;
    late = spk_late;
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
        ESP_LOGW(TAG, "enceinte : pas de flux après %d s, on lâche", SPK_CONNECT_TIMEOUT_MS / 1000);
        spk_drop();   /* la fin de liaison compte l'échec */
    }
}

/* L'essai en cours n'a pas abouti */
static void spk_failed(uint8_t status)
{
    spk.state = SPK_IDLE;
    spk.last_status = status;
    btstack_run_loop_remove_timer(&spk_watchdog);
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
        /* 0x67 : l'enceinte refuse faute de place, elle sert déjà un autre appareil */
        link_event(status == L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES ? "SPK FAIL BUSY" : "SPK FAIL");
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
    spk.announce = announce;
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
    btstack_run_loop_remove_timer(&spk_watchdog);
    btstack_run_loop_set_timer_handler(&spk_watchdog, spk_watchdog_cb);
    btstack_run_loop_set_timer(&spk_watchdog, SPK_CONNECT_TIMEOUT_MS);
    btstack_run_loop_add_timer(&spk_watchdog);
}

/* La liaison avec l'enceinte est tombée (ou a été lâchée) */
static void spk_released(void)
{
    bool was_streaming = spk.state == SPK_STREAMING, was_connecting = spk.state == SPK_CONNECTING;
    spk.cid = 0;
    tx_stop();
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
        if (cid == spk.cid && spk.state == SPK_CONNECTING) {
            if (s) {
                spk.cid = 0;   /* pas de liaison : pas de fin de liaison à attendre */
                spk_failed(s);
            }
        } else if (!s && spk.want && spk.state == SPK_IDLE && !spk.cid && !bd_addr_cmp(a, spk.id.addr)) {
            /* L'enceinte, rallumée, se reconnecte d'elle-même : on la configure sur cette liaison.
             * Pas depuis ce rappel : BTstack est au milieu de sa propre découverte. */
            ESP_LOGI(TAG, "l'enceinte revient d'elle-même");
            spk.tries = 0;
            spk_schedule(50);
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
        enc = btstack_sbc_encoder_bluedroid_init_instance(&enc_ctx);
        enc->configure(&enc_ctx, SBC_MODE_STANDARD,
                       a2dp_subevent_signaling_media_codec_sbc_configuration_get_block_length(packet),
                       a2dp_subevent_signaling_media_codec_sbc_configuration_get_subbands(packet),
                       (btstack_sbc_allocation_method_t)(a2dp_subevent_signaling_media_codec_sbc_configuration_get_allocation_method(packet) - 1),
                       rate, bp, mode);
        break;
    }
    case A2DP_SUBEVENT_STREAM_ESTABLISHED:
        if (a2dp_subevent_stream_established_get_local_seid(packet) != source_seid ||
            a2dp_subevent_stream_established_get_a2dp_cid(packet) != spk.cid)
            break;
        s = a2dp_subevent_stream_established_get_status(packet);
        if (s) {
            ESP_LOGW(TAG, "enceinte : flux refusé (0x%02x)", s);
            spk.last_status = s;
            spk_drop();   /* la fin de liaison compte l'échec */
            break;
        }
        a2dp_source_start_stream(spk.cid, source_seid);
        break;
    case A2DP_SUBEVENT_STREAM_STARTED:
        if (a2dp_subevent_stream_started_get_local_seid(packet) != source_seid || !enc)
            break;
        btstack_run_loop_remove_timer(&spk_watchdog);
        gap_set_class_of_device(COD_SPEAKER);
        if (spk.state != SPK_STREAMING) {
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
        }
        tx_start();
        break;
    case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW:
        if (spk.state == SPK_STREAMING && enc && tx.ready_to_send)
            send_media();
        break;
    case A2DP_SUBEVENT_STREAM_SUSPENDED:
        if (a2dp_subevent_stream_suspended_get_local_seid(packet) != source_seid)
            break;
        /* l'enceinte s'est mise en pause d'elle-même (sa touche) : la radio continue, on relance */
        tx_stop();
        ESP_LOGI(TAG, "enceinte : pause demandée par l'enceinte, relance");
        a2dp_source_start_stream(spk.cid, source_seid);
        break;
    case A2DP_SUBEVENT_COMMAND_REJECTED:
        ESP_LOGW(TAG, "enceinte : commande AVDTP 0x%02x refusée", a2dp_subevent_command_rejected_get_signal_identifier(packet));
        break;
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
    if (spk.want && !bd_addr_cmp(id.addr, spk.id.addr) && spk.state == SPK_STREAMING) {
        link_event("SPK ON %s", addr_str(spk.id.addr));   /* déjà reliée */
        link_event("SPK NAME %.36s", spk.id.name);
        return;
    }
    link_event("SPK CONNECTING %s", addr_str(id.addr));
    if (spk.cid) {
        /* une autre enceinte (ou un essai) est en cours : on la lâche d'abord */
        spk.pending = true;
        spk.next = id;
        spk_drop();
        return;
    }
    spk.id = id;
    spk.want = true;
    spk.known = false;
    spk.tries = 0;
    spk_connect(true);
}

static void spk_take_pending(void)
{
    spk.pending = false;
    spk.id = spk.next;
    spk.want = true;
    spk.known = false;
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
        bd_addr_copy(phone.addr, a);
        phone.name[0] = phone.title[0] = phone.artist[0] = phone.album[0] = 0;
        ESP_LOGI(TAG, "téléphone connecté");
        link_event("SINK ON %s", addr_str(a));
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
        if (avrcp_subevent_connection_established_get_status(packet))
            break;
        avrcp_subevent_connection_established_get_bd_addr(packet, a);
        uint16_t cid = avrcp_subevent_connection_established_get_avrcp_cid(packet);
        if (!phone.connected || bd_addr_cmp(a, phone.addr))
            break;   /* l'enceinte, par exemple : rien à lui demander */
        phone.avrcp_cid = cid;
        ESP_LOGI(TAG, "AVRCP avec le téléphone");
        avrcp_controller_get_supported_events(cid);
        break;
    }
    case AVRCP_SUBEVENT_CONNECTION_RELEASED:
        if (avrcp_subevent_connection_released_get_avrcp_cid(packet) == phone.avrcp_cid)
            phone.avrcp_cid = 0;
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
    case BTSTACK_EVENT_STATE:
        if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING && !on) {
            on = true;
            gap_local_bd_addr(a);
            ESP_LOGI(TAG, "Bluetooth en marche, adresse %s, nom « %s »", addr_str(a), CONFIG_BTLINK_DEVICE_NAME);
            link_event("BT ON %s", CONFIG_BTLINK_DEVICE_NAME);
            report_mode();
            spk.tries = 0;
            if (spk.want)
                spk_schedule(500);
        } else if (btstack_event_state_get_state(packet) == HCI_STATE_OFF && on) {
            on = false;
            scanning = false;
            tx_stop();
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
    case HCI_EVENT_CONNECTION_REQUEST:
        hci_event_connection_request_get_bd_addr(packet, a);
        incoming_note(a, hci_event_connection_request_get_class_of_device(packet));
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
    link_event("STAT bt=%d spk=%d tel=%d scan=%d tas=%u", on, (int)spk.state, phone.connected, scanning,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT));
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
