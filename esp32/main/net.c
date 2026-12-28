#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"
#include "btlink_proto.h"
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
#include "memoire.h"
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
static volatile bool scanning;       /* recherche de réseaux : aucune connexion pendant ce temps */
static volatile bool reconfig;       /* changement de réseau en cours (net_connect) */
static volatile uint8_t last_reason; /* cause de la dernière coupure (wifi_err_reason_t) */
static esp_timer_handle_t retry_timer;
static EventGroupHandle_t bits;
static SemaphoreHandle_t lock;   /* listes et écoute allument le Wi-Fi chacune de leur côté */

static void coex_poll(void *arg);

void net_no_nvs(void)
{
    nvs_usable = false;
}

/* Mode mise à jour, réseau injoignable : nouvel essai. La page n'est joignable que par lui. */
static void retry_cb(void *arg)
{
    if (net_updating() && !ip[0] && !scanning)
        net_connect();
}

void net_setup(void)
{
    bits = xEventGroupCreate();
    lock = xSemaphoreCreateMutex();
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = {.callback = coex_poll, .name = "coex"};
    if (esp_timer_create(&a, &t) == ESP_OK)
        esp_timer_start_periodic(t, 200000);
    const esp_timer_create_args_t r = {.callback = retry_cb, .name = "wifi_retry"};
    esp_timer_create(&r, &retry_timer);
}

bool net_updating(void)
{
    return inited && !strcmp(ev_prefix, "UPDATE");
}

/* Réseau reçu de la radio et que la mémoire des réglages n'a pas pu garder : il sert jusqu'à la
 * prochaine coupure. Sans lui, un modem dont la NVS est en panne ne pourrait plus rejoindre aucun
 * réseau, donc plus ouvrir sa page de mise à jour, la seule chose qui puisse encore le réparer. */
static char ram_ssid[33], ram_pass[65];
static bool ram_only;

bool net_creds_load(char *ssid, size_t ssid_size, char *pass, size_t pass_size)
{
    nvs_handle_t h;
    if (ram_only) {
        strlcpy(ssid, ram_ssid, ssid_size);
        strlcpy(pass, ram_pass, pass_size);
        return ssid[0] != 0;
    }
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
    bool ok = false;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        ok = nvs_set_str(h, "ssid", ssid) == ESP_OK && nvs_set_str(h, "pass", pass) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    ram_only = !ok;
    if (!ok) {
        ESP_LOGE(TAG, "mémoire des réglages en panne : le réseau n'est gardé que jusqu'à la prochaine coupure");
        strlcpy(ram_ssid, ssid, sizeof ram_ssid);
        strlcpy(ram_pass, pass, sizeof ram_pass);
    } else {
        memset(ram_pass, 0, sizeof ram_pass);
    }
    return true;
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
    /* Pendant qu'on change de réseau, le gestionnaire d'événements ne relance rien : sa tâche,
     * plus prioritaire, relancerait la connexion à l'ancien réseau avant que le nouveau soit posé,
     * et celui-ci serait refusé (« still connecting »). */
    reconfig = true;
    strlcpy(cur_ssid, ssid, sizeof cur_ssid);
    ip[0] = 0;
    last_reason = 0;
    xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
    esp_wifi_disconnect();   /* si l'on était déjà relié, repartir de zéro pour réannoncer l'adresse */
    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &sta);
    if (e != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_wifi_disconnect();
        e = esp_wifi_set_config(WIFI_IF_STA, &sta);
    }
    if (e != ESP_OK)
        ESP_LOGE(TAG, "réseau %s refusé par le pilote : %s", cur_ssid, esp_err_to_name(e));
    tries = 0;
    reconfig = false;
    esp_wifi_connect();
}

/* Les radios d'avant la version 0.8.0 n'affichent l'adresse de la page qu'après l'annonce d'un
 * point d'accès : le réseau de la maison leur est annoncé sous cette forme. Le nom est raccourci
 * s'il le faut, l'adresse doit tenir dans le message. Les radios récentes n'en tiennent pas compte
 * (« UPDATE V2 » les a prévenues). */
void net_announce_old(void)
{
    if (ip[0])
        link_event("UPDATE AP %.*s %s", (int)(BL_MSG_MAX - 1 - 10 - 1 - strlen(ip)), cur_ssid, ip);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!scanning)
            net_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ip[0] = 0;
        xEventGroupClearBits(bits, BIT_IP);
        if (!cur_ssid[0] || !started || scanning || reconfig)
            return;
        last_reason = ((const wifi_event_sta_disconnected_t *)data)->reason;
        if (++tries <= TRIES) {
            esp_wifi_connect();
        } else if (tries == TRIES + 1) {
            ESP_LOGW(TAG, "réseau %s injoignable (cause %u)", cur_ssid, last_reason);
            link_event("%s STA ECHEC", ev_prefix);
            xEventGroupSetBits(bits, BIT_FAIL);
            if (net_updating() && retry_timer)
                esp_timer_start_once(retry_timer, 15ull * 1000000);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
        tries = 0;
        ESP_LOGI(TAG, "relié au réseau %s, adresse %s", cur_ssid, ip);
        memoire_note(MEMOIRE_WIFI);
        link_event("%s STA %s", ev_prefix, ip);
        if (net_updating())
            net_announce_old();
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
    /* Mode mise à jour : le Wi-Fi sert la page, et tout le modem est à la mise à jour. Pas de
     * replay pendant ce temps. */
    if (net_updating())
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
    /* Mode mise à jour pris sans redémarrage (Bluetooth jamais lancé) alors que le replay ou une
     * recherche de réseaux avaient allumé le Wi-Fi : il sert maintenant la page, on n'y touche pas */
    if (net_updating())
        return;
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
    static int pref = -1;
    bool wifi = radio_on || net_updating();
    bool audio = radio_on && bt_audio_active();
    bt_radio_shared(wifi);      /* le son de l'enceinte part à un débit moindre tant que le Wi-Fi est allumé (bt.c) */
    /* Un téléphone joue : le Wi-Fi ne sert alors qu'à la page ou à une recherche de mise à jour, et c'est lui
     * qui attend. Quand le son vient du Wi-Fi (replay, radio en ligne) vers une enceinte, les deux se
     * partagent la radio à égalité, comme avant. Poste du 28/12/2026 : son du téléphone haché dès que le
     * Wi-Fi était relié. */
    int want = radio_on && bt_phone_playing() ? ESP_COEX_PREFER_BT : ESP_COEX_PREFER_BALANCE;
    if (want != pref && inited) {
        pref = want;
        esp_coex_preference_set((esp_coex_prefer_t)want);
        ESP_LOGI(TAG, "radio du module : %s", want == ESP_COEX_PREFER_BT ? "le Bluetooth d'abord (un téléphone joue)" : "partagée à égalité");
    }
    if (audio == told)
        return;
    told = audio;
    if (audio)
        esp_coex_status_bit_set(ESP_COEX_ST_TYPE_BT, ESP_COEX_BT_ST_A2DP_STREAMING);
    else
        esp_coex_status_bit_clear(ESP_COEX_ST_TYPE_BT, ESP_COEX_BT_ST_A2DP_STREAMING);
    ESP_LOGI(TAG, "priorité au son Bluetooth : %s", audio ? "oui" : "non");
}

/* ---------------------------------------------------------------- réglage depuis la radio */

bool net_update_start(void)
{
    if (!net_init("UPDATE"))
        return false;
    /* client du réseau de la maison, sans point d'accès ; la connexion part à l'événement de
     * démarrage, s'il y a un réseau enregistré */
    return esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK;
}

bool net_has_creds(void)
{
    char ssid[33], pass[65];
    return net_creds_load(ssid, sizeof ssid, pass, sizeof pass);
}

/* Allume le Wi-Fi s'il est éteint (hors mode mise à jour, où il l'est déjà). Verrou pris.
 * `*fresh` : il vient d'être allumé, l'événement de démarrage lancera la connexion. */
static bool radio_start(bool *fresh)
{
    *fresh = false;
    if (net_updating())
        return true;
    if (!net_init("NET"))
        return false;
    if (!radio_on) {
        xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
        radio_on = esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK;
        *fresh = radio_on;
    }
    return radio_on;
}

int net_scan(net_ap_t *out, int max)
{
    int n = -1;
    bool fresh;
    xSemaphoreTake(lock, portMAX_DELAY);
    scanning = true;             /* avant d'allumer : l'événement de démarrage ne lance pas de connexion */
    bool on = radio_start(&fresh);
    if (on) {
        uint16_t count = 24;
        wifi_ap_record_t *rec = calloc(count, sizeof *rec);
        wifi_scan_config_t cfg = {.show_hidden = false};
        if (!ip[0])
            esp_wifi_disconnect();       /* une connexion en cours ferait refuser la recherche */
        esp_err_t e = esp_wifi_scan_start(&cfg, true);
        if (e != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(400));
            e = esp_wifi_scan_start(&cfg, true);
        }
        if (e == ESP_OK && rec && esp_wifi_scan_get_ap_records(&count, rec) == ESP_OK) {
            /* du plus fort au plus faible ; un même nom vu sur plusieurs bornes n'est gardé qu'une fois */
            n = 0;
            for (int i = 0; i < count && n < max; i++) {
                const char *name = (const char *)rec[i].ssid;
                bool seen = !name[0];
                for (int k = 0; k < n && !seen; k++)
                    seen = !strcmp(out[k].ssid, name);
                if (seen)
                    continue;
                strlcpy(out[n].ssid, name, sizeof out[n].ssid);
                out[n].rssi = rec[i].rssi;
                out[n].secure = rec[i].authmode != WIFI_AUTH_OPEN;
                n++;
            }
        } else {
            ESP_LOGW(TAG, "recherche de réseaux : %s", esp_err_to_name(e));
            if (e == ESP_OK)
                esp_wifi_clear_ap_list();
        }
        free(rec);
    }
    scanning = false;
    if (on && !ip[0]) {
        tries = 0;
        net_connect();           /* reprend la connexion interrompue, s'il y a un réseau enregistré */
    }
    xSemaphoreGive(lock);
    return n;
}

net_result_t net_join(uint32_t ms)
{
    bool fresh;
    if (!net_has_creds())
        return NET_NO_CREDS;
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = radio_start(&fresh);
    if (ok && !fresh)
        net_connect();           /* déjà allumé : repartir de zéro, avec le réseau enregistré */
    xSemaphoreGive(lock);
    if (!ok)
        return NET_ERROR;
    EventBits_t b = xEventGroupWaitBits(bits, BIT_IP | BIT_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms));
    return b & BIT_IP ? NET_OK : NET_UNREACHABLE;
}

const char *net_fail_cause(void)
{
    switch (last_reason) {
    case WIFI_REASON_NO_AP_FOUND:
        return "ABSENT";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
        return "PASS";
    default:
        return "AUTRE";
    }
}

bool net_forget(void)
{
    net_creds_save("", "");
    xSemaphoreTake(lock, portMAX_DELAY);
    cur_ssid[0] = 0;             /* la coupure qui suit n'est pas à réparer */
    if (inited && (radio_on || net_updating()))
        esp_wifi_disconnect();
    ip[0] = 0;
    xEventGroupClearBits(bits, BIT_IP | BIT_FAIL);
    xSemaphoreGive(lock);
    return true;
}

bool net_radio_on(void)
{
    return radio_on || net_updating();
}
