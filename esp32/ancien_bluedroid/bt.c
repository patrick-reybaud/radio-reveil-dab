#include "bt.h"

#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "esp_a2dp_api.h"
#include "esp_a2dp_legacy_api.h"
#include "esp_avrc_api.h"
#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "link.h"
#include "nvs.h"
#include "sdkconfig.h"

/* Deux usages, un seul à la fois : la pile A2DP d'ESP-IDF ne gère qu'une liaison audio et un
 * seul rôle (récepteur OU émetteur, une fois initialisée).
 *
 *   récepteur (par défaut) : le téléphone se connecte au poste, son son part vers la radio ;
 *   émetteur              : le poste se connecte à une enceinte et lui envoie le son de la radio.
 *
 * Le rôle et l'enceinte choisie sont gardés en NVS. Pour changer de rôle, le modem redémarre :
 * c'est plus sûr que de démonter la pile à chaud (un redémarrage intempestif a été vu ainsi). */

static const char *TAG = "bt";

#define NVS_NS "bt"
#define SPK_TRIES 3              /* tentatives de connexion à l'enceinte avant d'abandonner */
#define SPK_RETRY_MS 4000

static bool on, scanning, source_role;
static esp_bd_addr_t spk_addr;
static char spk_name[33];
static int spk_tries;
static bool spk_connected;
static TimerHandle_t spk_timer;
static esp_bd_addr_t phone_addr;     /* téléphone connecté (récepteur) */
static bool phone_connected;

static void addr_text(const uint8_t *a, char *out)
{
    sprintf(out, "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
}

static bool addr_parse(const char *s, esp_bd_addr_t out)
{
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        out[i] = (uint8_t)v[i];
    return true;
}

/* ---------------------------------------------------------------- rôle gardé en NVS */

static void role_load(void)
{
    nvs_handle_t h;
    source_role = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return;
    uint8_t role = 0;
    size_t len = sizeof spk_addr, nlen = sizeof spk_name;
    if (nvs_get_u8(h, "role", &role) == ESP_OK && role == 1 && nvs_get_blob(h, "spk", spk_addr, &len) == ESP_OK &&
        len == sizeof spk_addr) {
        source_role = true;
        if (nvs_get_str(h, "spk_name", spk_name, &nlen) != ESP_OK)
            spk_name[0] = 0;
    }
    nvs_close(h);
}

/* Enregistre le rôle voulu et redémarre dessus */
static void role_switch(bool source, const esp_bd_addr_t addr, const char *name)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "role", source ? 1 : 0);
        if (source) {
            nvs_set_blob(h, "spk", addr, sizeof(esp_bd_addr_t));
            nvs_set_str(h, "spk_name", name ? name : "");
        }
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "redémarrage en %s", source ? "émetteur vers une enceinte" : "récepteur du téléphone");
    vTaskDelay(pdMS_TO_TICKS(300));   /* le temps que l'événement parte vers la radio */
    esp_restart();
}

/* ---------------------------------------------------------------- émetteur vers une enceinte */

static void spk_connect_now(void)
{
    char a[18];
    addr_text(spk_addr, a);
    ESP_LOGI(TAG, "connexion à l'enceinte %s (%s), essai %d", a, spk_name, spk_tries + 1);
    link_event("SPK CONNECTING %s", a);
    esp_a2d_source_connect(spk_addr);
}

static void spk_timer_cb(TimerHandle_t t)
{
    if (spk_connected)
        return;
    if (++spk_tries >= SPK_TRIES) {
        /* L'enceinte ne répond pas : retour au récepteur, pour que le téléphone puisse revenir */
        ESP_LOGW(TAG, "enceinte injoignable");
        link_event("SPK FAIL");
        role_switch(false, NULL, NULL);
        return;
    }
    spk_connect_now();
    xTimerStart(spk_timer, 0);
}

/* Son demandé par la pile pour l'enceinte : ce que la radio a envoyé, du silence sinon */
static volatile uint32_t src_calls, src_bytes, src_padded, src_peak;
static int32_t source_data_cb(uint8_t *buf, int32_t len)
{
    if (len < 0 || !buf)
        return 0;
    uint32_t got = audio_read(buf, (uint32_t)len / 4u) * 4u;
    if (got < (uint32_t)len)
        memset(buf + got, 0, (size_t)len - got);
    /* diagnostic : volume de son fourni et niveau crête */
    const int16_t *s = (const int16_t *)buf;
    uint32_t peak = src_peak;
    for (uint32_t i = 0; i < got / 2u; i++) {
        uint32_t a = (uint32_t)(s[i] < 0 ? -s[i] : s[i]);
        if (a > peak)
            peak = a;
    }
    src_peak = peak;
    src_calls++;
    src_bytes += (uint32_t)len;
    src_padded += (uint32_t)len - got;
    return len;
}

void bt_source_stats_log(void)
{
    static uint32_t calls, bytes, padded;
    if (!source_role)
        return;
    ESP_LOGI(TAG, "enceinte : %lu appels, %lu octets demandés (%lu trames/s), dont %lu de silence, crête %lu",
             (unsigned long)(src_calls - calls), (unsigned long)(src_bytes - bytes),
             (unsigned long)((src_bytes - bytes) / 4u / 5u), (unsigned long)(src_padded - padded),
             (unsigned long)src_peak);
    calls = src_calls;
    bytes = src_bytes;
    padded = src_padded;
    src_peak = 0;
}

/* ---------------------------------------------------------------- AVRCP : morceau en cours */

/* Le téléphone donne, par AVRCP, le titre, l'artiste et l'album du morceau qu'il joue, et prévient
 * quand le morceau change ou que la lecture s'arrête. Les notifications AVRCP ne valent qu'une
 * fois : on se réinscrit après chacune. */
static uint8_t avrc_tl;
static esp_avrc_rn_evt_cap_mask_t avrc_caps;

static uint8_t next_tl(void)
{
    avrc_tl = (avrc_tl + 1) & 0x0F;
    return avrc_tl;
}

static void avrc_ask_metadata(void)
{
    esp_avrc_ct_send_metadata_cmd(next_tl(), ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST | ESP_AVRC_MD_ATTR_ALBUM);
}

static void avrc_register(uint8_t event_id)
{
    if (esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_TEST, &avrc_caps, event_id))
        esp_avrc_ct_send_register_notification_cmd(next_tl(), event_id, 0);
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

static void avrc_ct_cb(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *p)
{
    switch (event) {
    case ESP_AVRC_CT_CONNECTION_STATE_EVT:
        if (p->conn_stat.connected && !source_role) {
            esp_avrc_ct_send_get_rn_capabilities_cmd(next_tl());
            avrc_ask_metadata();
        }
        break;
    case ESP_AVRC_CT_GET_RN_CAPABILITIES_RSP_EVT:
        avrc_caps.bits = p->get_rn_caps_rsp.evt_set.bits;
        avrc_register(ESP_AVRC_RN_TRACK_CHANGE);
        avrc_register(ESP_AVRC_RN_PLAY_STATUS_CHANGE);
        break;
    case ESP_AVRC_CT_CHANGE_NOTIFY_EVT:
        if (p->change_ntf.event_id == ESP_AVRC_RN_TRACK_CHANGE) {
            avrc_ask_metadata();
            avrc_register(ESP_AVRC_RN_TRACK_CHANGE);
        } else if (p->change_ntf.event_id == ESP_AVRC_RN_PLAY_STATUS_CHANGE) {
            link_event(p->change_ntf.event_parameter.playback == ESP_AVRC_PLAYBACK_PLAYING ? "META STATE PLAY"
                                                                                            : "META STATE PAUSE");
            avrc_register(ESP_AVRC_RN_PLAY_STATUS_CHANGE);
        }
        break;
    case ESP_AVRC_CT_METADATA_RSP_EVT: {
        /* « META T <titre> », « META A <artiste> », « META B <album> » : 40 octets au plus */
        char kind = p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_TITLE ? 'T'
                    : p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ARTIST ? 'A'
                    : p->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_ALBUM ? 'B' : 0;
        if (kind && p->meta_rsp.attr_text) {
            int n = utf8_cut(p->meta_rsp.attr_text, p->meta_rsp.attr_length, 40);
            link_event("META %c %.*s", kind, n, (const char *)p->meta_rsp.attr_text);
        }
        break;
    }
    default:
        break;
    }
}

static void avrc_tg_cb(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *p)
{
    (void)event;
    (void)p;   /* émetteur : l'enceinte peut parler au poste (volume) ; rien à en faire pour l'instant */
}

/* ---------------------------------------------------------------- événements A2DP */

static void a2d_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *p)
{
    switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT: {
        const uint8_t *a = p->conn_stat.remote_bda;
        char at[18];
        addr_text(a, at);
        if (source_role) {
            if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
                ESP_LOGI(TAG, "enceinte connectée");
                spk_connected = true;
                spk_tries = 0;
                xTimerStop(spk_timer, 0);
                link_event("SPK ON %s", at);
                link_event("SPK NAME %.36s", spk_name);
                esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
            } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                bool was = spk_connected;
                spk_connected = false;
                ESP_LOGI(TAG, "enceinte déconnectée");
                if (was) {
                    /* coupée ou hors de portée : on retente, puis on abandonne */
                    link_event("SPK LOST");
                    spk_tries = 0;
                }
                xTimerStart(spk_timer, 0);
            }
        } else {
            if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
                ESP_LOGI(TAG, "téléphone connecté");
                memcpy(phone_addr, p->conn_stat.remote_bda, sizeof phone_addr);
                phone_connected = true;
                link_event("SINK ON %s", at);
                esp_bt_gap_read_remote_name(p->conn_stat.remote_bda);
                /* un seul téléphone : on cesse d'être visible tant qu'il est là */
                esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
            } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                ESP_LOGI(TAG, "téléphone déconnecté");
                phone_connected = false;
                link_event("SINK OFF");
                esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
            }
        }
        break;
    }
    case ESP_A2D_AUDIO_CFG_EVT:
        if (source_role && p->audio_cfg.mcc.type == ESP_A2D_MCT_SBC) {
            const esp_a2d_cie_sbc_t *c = &p->audio_cfg.mcc.cie.sbc_info;
            ESP_LOGI(TAG, "enceinte : SBC fréquence %x, canaux %x, blocs %x, sous-bandes %x, bitpool %u-%u",
                     c->samp_freq, c->ch_mode, c->block_len, c->num_subbands, c->min_bitpool, c->max_bitpool);
            link_event("SPK CFG sf=%x ch=%x bp=%u-%u", c->samp_freq, c->ch_mode, c->min_bitpool, c->max_bitpool);
        }
        if (!source_role && p->audio_cfg.mcc.type == ESP_A2D_MCT_SBC) {
            uint8_t sf = p->audio_cfg.mcc.cie.sbc_info.samp_freq;
            uint32_t hz = sf & ESP_A2D_SBC_CIE_SF_48K ? 48000 : sf & ESP_A2D_SBC_CIE_SF_44K ? 44100 : 0;
            ESP_LOGI(TAG, "format du flux : SBC %lu Hz", (unsigned long)hz);
            if (hz) {
                audio_set_rate(hz);
                link_event("SINK RATE %lu", (unsigned long)hz);
            } else {
                link_event("ERR SINK frequence non geree");
            }
        }
        break;
    case ESP_A2D_AUDIO_STATE_EVT: {
        bool started = p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED;
        ESP_LOGI(TAG, "lecture %s", started ? "en cours" : "arrêtée");
        link_event(source_role ? (started ? "SPK PLAY" : "SPK PAUSE") : (started ? "SINK PLAY" : "SINK PAUSE"));
        break;
    }
    case ESP_A2D_MEDIA_CTRL_ACK_EVT:
        /* Émetteur : l'enceinte est prête → on démarre le flux */
        if (source_role && p->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS &&
            p->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY)
            esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
        break;
    default:
        break;
    }
}

/* PCM décodé par la pile Bluetooth (16 bits stéréo) */
static void sink_data_cb(const uint8_t *buf, uint32_t len)
{
    audio_write(buf, len);
}

/* ---------------------------------------------------------------- GAP */

static void gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *p)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (p->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "appairé avec %s", p->auth_cmpl.device_name);
            link_event("PAIRED %.36s", (const char *)p->auth_cmpl.device_name);
        } else {
            ESP_LOGW(TAG, "appairage refusé (%d)", p->auth_cmpl.stat);
            link_event("ERR PAIR %d", p->auth_cmpl.stat);
        }
        break;
    case ESP_BT_GAP_CFM_REQ_EVT:
        /* pas d'écran pour montrer le code : on accepte */
        esp_bt_gap_ssp_confirm_reply(p->cfm_req.bda, true);
        break;
    case ESP_BT_GAP_READ_REMOTE_NAME_EVT:
        if (p->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS)
            link_event("SINK NAME %.36s", (const char *)p->read_rmt_name.rmt_name);
        break;
    case ESP_BT_GAP_DISC_RES_EVT: {
        /* Un appareil trouvé : on ne garde que les appareils audio (casques, enceintes) */
        char name[20] = "";
        int rssi = 0;
        bool audio = true;
        for (int i = 0; i < p->disc_res.num_prop; i++) {
            const esp_bt_gap_dev_prop_t *pr = &p->disc_res.prop[i];
            if (pr->type == ESP_BT_GAP_DEV_PROP_RSSI) {
                rssi = *(int8_t *)pr->val;
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_COD) {
                uint32_t cod = *(uint32_t *)pr->val;
                audio = esp_bt_gap_get_cod_major_dev(cod) == ESP_BT_COD_MAJOR_DEV_AV;
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_BDNAME) {
                snprintf(name, sizeof name, "%.*s", pr->len, (const char *)pr->val);
            } else if (pr->type == ESP_BT_GAP_DEV_PROP_EIR && !name[0]) {
                uint8_t len = 0;
                uint8_t *n = esp_bt_gap_resolve_eir_data(pr->val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                if (!n)
                    n = esp_bt_gap_resolve_eir_data(pr->val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
                if (n)
                    snprintf(name, sizeof name, "%.*s", len, (const char *)n);
            }
        }
        if (!audio)
            break;
        char at[18];
        addr_text(p->disc_res.bda, at);
        link_event("FOUND %s %d %s", at, rssi, name);
        break;
    }
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
        /* Une recherche dure une dizaine de secondes : on la relance tant qu'elle est demandée */
        if (p->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED && scanning)
            esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 8, 0);
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- mise en route */

static esp_err_t bt_on(void)
{
    static bool ble_released;
    esp_err_t e;
    role_load();
    if (!ble_released) {
        esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
        ble_released = true;
    }
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    if ((e = esp_bt_controller_init(&cfg)) != ESP_OK)
        return e;
    if ((e = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT)) != ESP_OK)
        return e;
    esp_bluedroid_config_t bcfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    if ((e = esp_bluedroid_init_with_cfg(&bcfg)) != ESP_OK)
        return e;
    if ((e = esp_bluedroid_enable()) != ESP_OK)
        return e;
    esp_bt_gap_register_callback(gap_cb);
    esp_bt_gap_set_device_name(CONFIG_BTLINK_DEVICE_NAME);
    /* Appairage simple, sans code à confirmer (le poste n'affiche pas de code). Pour les vieux
     * appareils, code fixe 0000. */
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof iocap);
    esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
    esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin);
    /* AVRCP avant A2DP, comme dans les exemples d'Espressif : titre du morceau (récepteur),
     * dialogue avec l'enceinte (émetteur) */
    esp_avrc_ct_register_callback(avrc_ct_cb);
    esp_avrc_ct_init();
    if (source_role) {
        esp_avrc_tg_register_callback(avrc_tg_cb);
        esp_avrc_tg_init();
    }
    esp_a2d_register_callback(a2d_cb);

    if (source_role) {
        /* Émetteur : la pile encode en SBC le PCM à 44,1 kHz qu'on lui fournit */
        audio_set_rate(44100);
        esp_a2d_source_register_data_callback(source_data_cb);
        if ((e = esp_a2d_source_init()) != ESP_OK)
            return e;
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        spk_timer = xTimerCreate("spk", pdMS_TO_TICKS(SPK_RETRY_MS), pdFALSE, NULL, spk_timer_cb);
        spk_tries = 0;
        vTaskDelay(pdMS_TO_TICKS(200));
        spk_connect_now();
        xTimerStart(spk_timer, 0);
        return ESP_OK;
    }
    /* Récepteur : la pile décode le SBC et remet du PCM */
    esp_a2d_sink_register_data_callback(sink_data_cb);
    if ((e = esp_a2d_sink_init()) != ESP_OK)
        return e;
    return esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
}

static void bt_off(void)
{
    scanning = false;
    if (source_role)
        esp_a2d_source_deinit();
    else
        esp_a2d_sink_deinit();
    if (source_role)
        esp_avrc_tg_deinit();
    esp_avrc_ct_deinit();
    esp_bluedroid_disable();
    esp_bluedroid_deinit();
    esp_bt_controller_disable();
    esp_bt_controller_deinit();
}

bool bt_is_on(void)
{
    return on;
}

bool bt_is_source(void)
{
    return on && source_role;
}

bool bt_command(const char *cmd)
{
    if (!strcmp(cmd, "PING")) {
        link_event("PONG");
    } else if (!strcmp(cmd, "BT ON")) {
        esp_err_t e = on ? ESP_OK : bt_on();
        on = e == ESP_OK;
        if (on) {
            link_event("BT ON %s", CONFIG_BTLINK_DEVICE_NAME);
            bt_command("MODE");
        } else {
            link_event("ERR BT %s", esp_err_to_name(e));
        }
    } else if (!strcmp(cmd, "BT OFF")) {
        if (on)
            bt_off();
        on = false;
        link_event("BT OFF");
    } else if (!strcmp(cmd, "MODE")) {
        /* Rôle en cours : la radio le redemande quand la liaison se rétablit */
        if (!on) {
            link_event("MODE OFF");
        } else if (source_role) {
            char a[18];
            addr_text(spk_addr, a);
            link_event("MODE SPK %s", a);
            link_event("SPK NAME %.36s", spk_name);
            if (spk_connected)
                link_event("SPK ON %s", a);
        } else {
            link_event("MODE SINK");
        }
    } else if (!strncmp(cmd, "SPK CONNECT ", 12)) {
        /* « SPK CONNECT <adresse> <nom> » : bascule vers l'enceinte (redémarrage) */
        esp_bd_addr_t a;
        if (!addr_parse(cmd + 12, a)) {
            link_event("ERR adresse");
        } else {
            const char *name = strlen(cmd) > 12 + 17 ? cmd + 12 + 18 : "";
            link_event("SPK CONNECTING %.17s", cmd + 12);
            role_switch(true, a, name);
        }
    } else if (!strncmp(cmd, "AVRC ", 5)) {
        /* commande du lecteur du téléphone : AVRC PLAY | PAUSE | NEXT | PREV */
        const char *k = cmd + 5;
        uint8_t code = !strcmp(k, "PLAY") ? ESP_AVRC_PT_CMD_PLAY : !strcmp(k, "PAUSE") ? ESP_AVRC_PT_CMD_PAUSE
                       : !strcmp(k, "NEXT") ? ESP_AVRC_PT_CMD_FORWARD : !strcmp(k, "PREV") ? ESP_AVRC_PT_CMD_BACKWARD : 0;
        if (!code || !on || source_role) {
            link_event("ERR AVRC");
        } else {
            esp_avrc_ct_send_passthrough_cmd(next_tl(), code, ESP_AVRC_PT_CMD_STATE_PRESSED);
            esp_avrc_ct_send_passthrough_cmd(next_tl(), code, ESP_AVRC_PT_CMD_STATE_RELEASED);
        }
    } else if (!strcmp(cmd, "SINK DISCONNECT")) {
        /* l'utilisateur revient à la radio : on lâche le téléphone */
        if (on && !source_role && phone_connected)
            esp_a2d_sink_disconnect(phone_addr);
        else
            link_event("SINK OFF");
    } else if (!strcmp(cmd, "SPK OFF")) {
        /* retour au récepteur du téléphone (redémarrage) */
        link_event("SPK OFF");
        role_switch(false, NULL, NULL);
    } else if (!strcmp(cmd, "SCAN ON")) {
        if (!on) {
            link_event("ERR Bluetooth coupe");
        } else {
            scanning = true;
            esp_err_t e = esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 8, 0);
            link_event(e == ESP_OK ? "SCAN ON" : "ERR SCAN %s", esp_err_to_name(e));
        }
    } else if (!strcmp(cmd, "SCAN OFF")) {
        scanning = false;
        if (on)
            esp_bt_gap_cancel_discovery();
        link_event("SCAN OFF");
    } else if (!strcmp(cmd, "STAT")) {
        link_event("STAT bt=%d spk=%d scan=%d tas=%u", on, source_role, scanning,
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT));
    } else {
        ESP_LOGW(TAG, "commande inconnue : %s", cmd);
        return false;
    }
    return true;
}
