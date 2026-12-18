#include "net.h"

#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "esp_coexist.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "link.h"
#include "nvs.h"

static const char *TAG = "wifi";

#define NVS_NS "wifi"
#define BIT_IP BIT0
#define BIT_FAIL BIT1
#define TRIES 5

static bool inited, started, netifs;
static bool nvs_usable = true;
static const char *ev_prefix = "NET";
static char cur_ssid[33], ip[16];
static int tries;
static EventGroupHandle_t bits;
static SemaphoreHandle_t lock;   /* listes et écoute allument le Wi-Fi chacune de leur côté */

static void coex_poll(void *arg);

void net_no_nvs(void)
{
    nvs_usable = false;
}

void net_setup(void)
{
    bits = xEventGroupCreate();
    lock = xSemaphoreCreateMutex();
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = {.callback = coex_poll, .name = "coex"};
    if (esp_timer_create(&a, &t) == ESP_OK)
        esp_timer_start_periodic(t, 200000);
}

bool net_creds_load(char *ssid, size_t ssid_size, char *pass, size_t pass_size)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return false;
    bool ok = nvs_get_str(h, "ssid", ssid, &ssid_size) == ESP_OK && nvs_get_str(h, "pass", pass, &pass_size) == ESP_OK &&
              ssid[0];
    nvs_close(h);
    return ok;
}

bool net_creds_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_set_str(h, "ssid", ssid) == ESP_OK && nvs_set_str(h, "pass", pass) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

void net_connect(void)
{
    char ssid[33], pass[65];
    wifi_config_t sta = {0};
    if (!net_creds_load(ssid, sizeof ssid, pass, sizeof pass))
        return;
    /* champs de 32 et 64 octets, sans zéro final quand ils sont pleins */
    memcpy(sta.sta.ssid, ssid, strnlen(ssid, sizeof sta.sta.ssid));
    memcpy(sta.sta.password, pass, strnlen(pass, sizeof sta.sta.password));
    strlcpy(cur_ssid, ssid, sizeof cur_ssid);
    tries = 0;
    ip[0] = 0;
    xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
    esp_wifi_disconnect();   /* si l'on était déjà relié, repartir de zéro pour réannoncer l'adresse */
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        net_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ip[0] = 0;
        xEventGroupClearBits(bits, BIT_IP);
        if (!cur_ssid[0] || !started)
            return;
        if (++tries <= TRIES) {
            esp_wifi_connect();
        } else if (tries == TRIES + 1) {
            ESP_LOGW(TAG, "réseau %s injoignable", cur_ssid);
            link_event("%s STA ECHEC", ev_prefix);
            xEventGroupSetBits(bits, BIT_FAIL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
        tries = 0;
        ESP_LOGI(TAG, "relié au réseau %s, adresse %s", cur_ssid, ip);
        link_event("%s STA %s", ev_prefix, ip);
        xEventGroupSetBits(bits, BIT_IP);
    }
}

bool net_init(const char *prefix)
{
    ev_prefix = prefix;
    started = true;
    if (inited)
        return true;
    /* Les interfaces ne se créent qu'une fois : après un échec du pilote ci-dessous, les recréer
     * à l'essai suivant arrêtait le modem (assertion d'ESP-IDF) */
    if (!netifs) {
        esp_netif_init();
        esp_event_loop_create_default();
        esp_netif_create_default_wifi_ap();
        esp_netif_create_default_wifi_sta();
        netifs = true;
    }
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = nvs_usable;    /* mémoire des réglages en panne : le Wi-Fi s'en passe */
    esp_err_t e = esp_wifi_init(&init);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "initialisation : %s", esp_err_to_name(e));
        return false;
    }
    /* réglages Wi-Fi relus en NVS par net_connect() : pas de seconde copie dans celle du pilote */
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    inited = true;
    return true;
}

const char *net_ssid(void)
{
    return cur_ssid;
}

const char *net_ip(void)
{
    return ip;
}

static bool radio_on;   /* esp_wifi_start() fait pour le replay */

net_result_t net_up(uint32_t ms)
{
    char ssid[33], pass[65];
    /* Mode mise à jour : le Wi-Fi sert le point d'accès et la page. Le replay le ferait passer en
     * client seul, et le point d'accès disparaîtrait. */
    if (inited && !strcmp(ev_prefix, "UPDATE"))
        return NET_ERROR;
    if (ip[0])
        return NET_OK;
    if (!net_creds_load(ssid, sizeof ssid, pass, sizeof pass))
        return NET_NO_CREDS;
    bool ok = true;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!net_init("NET")) {
        ok = false;
    } else if (!radio_on) {
        xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
        radio_on = ok = esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK;
    } else if (xEventGroupGetBits(bits) & BIT_FAIL) {
        net_connect();       /* échec précédent : nouvelle série d'essais */
    }
    xSemaphoreGive(lock);
    if (!ok)
        return NET_ERROR;
    EventBits_t b = xEventGroupWaitBits(bits, BIT_IP | BIT_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms));
    return b & BIT_IP ? NET_OK : NET_UNREACHABLE;
}

void net_down(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!radio_on) {
        xSemaphoreGive(lock);
        return;
    }
    started = false;         /* la coupure qui suit est voulue : ne pas se reconnecter */
    radio_on = false;
    esp_wifi_stop();
    ip[0] = 0;
    xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "coupé");
    link_event("NET OFF");
}

/* Priorité au son Bluetooth pendant que le Wi-Fi est allumé */
static void coex_poll(void *arg)
{
    /* La pile Bluetooth d'ESP-IDF le fait elle-même ; BTstack ne connaît pas cette fonction. Sans
     * elle, la radio partage son temps comme si aucun son ne circulait, et l'enceinte hache. */
    static bool told;
    bool audio = radio_on && bt_audio_active();
    if (audio == told)
        return;
    told = audio;
    if (audio)
        esp_coex_status_bit_set(ESP_COEX_ST_TYPE_BT, ESP_COEX_BT_ST_A2DP_STREAMING);
    else
        esp_coex_status_bit_clear(ESP_COEX_ST_TYPE_BT, ESP_COEX_BT_ST_A2DP_STREAMING);
    ESP_LOGI(TAG, "priorité au son Bluetooth : %s", audio ? "oui" : "non");
}
