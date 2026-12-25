/* Banc d'essai : le vrai serveur web du module (update.c, sonscat.c) sur un ESP32 émulé, joint depuis
 * le Mac par la carte réseau de QEMU. Ce fichier tient lieu du reste du module (liaison, Wi-Fi,
 * Bluetooth, replay) et de la radio : une radio simulée qui range les sons en mémoire et répond par
 * les messages de la vraie (firmware/App/audio/sons.h), à son rythme, depuis une autre tâche.
 *
 * essai.sh interroge le serveur avec curl ; la commande « POST /banc/fin » lui rend le compte des
 * anomalies vues d'ici (message trop long pour la liaison, pile du serveur). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bt.h"
#include "board.h"
#include "btlink_proto.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "majnet.h"
#include "net.h"
#include "nvs_flash.h"
#include "replay.h"
#include "update.h"

#define SLOTS 8
#define MAX_BYTES (8u * 1024u * 1024u)
#define NAME 31

static int fails;
static QueueHandle_t to_radio;          /* messages du module, traités par la tâche « radio » */

/* ---------------------------------------------------------------- la radio */

static struct {
    bool used;
    uint32_t size;
    char name[NAME];
} cat[SLOTS];
static char next_name[NAME], ft_err[BL_MSG_MAX];
static uint32_t rx_size, rx_got, rx_crc;
static int rx_slot = -1;
static bool rx_mp3;
static uint8_t head[4];
static bool radio_old;                  /* radio d'avant la version 0.14.0 : elle ne répond pas */

static void answer(const char *fmt, ...)
{
    char m[BL_MSG_MAX + 1];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio → %s\n", m);
    update_sons_command(m);
}

static void radio_task(void *arg)
{
    char m[BL_MSG_MAX];
    for (;;) {
        xQueueReceive(to_radio, m, portMAX_DELAY);
        if (radio_old)
            continue;
        vTaskDelay(pdMS_TO_TICKS(30));          /* un échange de la liaison */
        if (!strncmp(m, "SON NOM ", 8)) {
            strlcpy(next_name, m + 8, sizeof next_name);
        } else if (!strcmp(m, "SON ?")) {
            int n = 0;
            for (int i = 0; i < SLOTS; i++)
                if (cat[i].used) {
                    answer("SON = %d %lu %s", i, (unsigned long)cat[i].size, cat[i].name);
                    vTaskDelay(pdMS_TO_TICKS(10));
                    n++;
                }
            answer("SON FIN %d %d %lu", n, SLOTS, (unsigned long)MAX_BYTES);
        } else if (!strncmp(m, "SON DEL ", 8)) {
            int i = atoi(m + 8);
            if (i >= 0 && i < SLOTS) {
                cat[i].used = false;
                answer("SON DEL OK %d", i);
            } else {
                answer("SON DEL ERR %d", i);
            }
        }
    }
}

void link_event(const char *fmt, ...)
{
    char m[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio ← %s%s\n", m, n >= BL_MSG_MAX ? "   (TROP LONG)" : "");
    fails += n >= BL_MSG_MAX;
    m[BL_MSG_MAX - 1] = 0;
    xQueueSend(to_radio, m, 0);
}
bool link_event_room(unsigned n) { return true; }
bool link_is_up(void) { return true; }
esp_err_t link_file_begin(uint32_t size) { return ESP_ERR_TIMEOUT; }

esp_err_t link_file_begin_sound(uint32_t size)
{
    vTaskDelay(pdMS_TO_TICKS(80));              /* « SON NOM » puis « FILE SON » : deux échanges */
    ft_err[0] = 0;
    rx_slot = -1;
    if (radio_old)
        return ESP_ERR_TIMEOUT;
    if (size < 2048 || size > MAX_BYTES) {
        strcpy(ft_err, "ERR taille");
        return ESP_FAIL;
    }
    for (int i = SLOTS - 1; i >= 0; i--) {
        if (!cat[i].used)
            rx_slot = i;
        else if (!strcmp(cat[i].name, next_name)) {
            strcpy(ft_err, "ERR nom deja pris");
            return ESP_FAIL;
        }
    }
    if (rx_slot < 0) {
        strcpy(ft_err, "ERR plein");
        return ESP_FAIL;
    }
    rx_size = size;
    rx_got = rx_crc = 0;
    printf("   radio : « FILE SON %lu », « %s », emplacement %d\n", (unsigned long)size, next_name, rx_slot);
    return ESP_OK;
}

esp_err_t link_file_write(const uint8_t *d, size_t n)
{
    if (!rx_got && n >= 4)
        memcpy(head, d, 4);
    rx_crc = bl_crc32(rx_crc, d, n);
    rx_got += n;
    /* débit de la vraie liaison, au plus : 250 ko/s */
    vTaskDelay(pdMS_TO_TICKS(n / 250 + 1));
    return ESP_OK;
}

esp_err_t link_file_end(uint32_t crc)
{
    rx_mp3 = !memcmp(head, "ID3", 3) || (head[0] == 0xFF && (head[1] & 0xE0) == 0xE0);
    bool ok = rx_slot >= 0 && rx_got == rx_size && crc == rx_crc;
    printf("   radio : %lu octets sur %lu, CRC %s, %s\n", (unsigned long)rx_got, (unsigned long)rx_size, ok ? "bon" : "FAUX",
           rx_mp3 ? "MP3" : "pas un MP3");
    if (!ok) {
        strcpy(ft_err, rx_got == rx_size ? "ERR crc" : "ERR incomplet");
        return ESP_FAIL;
    }
    if (!rx_mp3) {
        strcpy(ft_err, "ERR pas un MP3");
        return ESP_FAIL;
    }
    cat[rx_slot].used = true;
    cat[rx_slot].size = rx_size;
    strlcpy(cat[rx_slot].name, next_name, sizeof cat[rx_slot].name);
    rx_slot = -1;
    return ESP_OK;
}
void link_file_abort(void) { printf("   radio : « FILE ABORT »\n"); rx_slot = -1; }
/* comme la vraie liaison : ce qui suit « FILE » */
const char *link_file_error(void) { return ft_err[0] ? ft_err + 4 : ""; }
uint32_t link_file_done(void) { return rx_got; }

/* ---------------------------------------------------------------- le reste du module */

static char ip[16], rf_key[64];
static SemaphoreHandle_t have_ip;
static int holds;
bool bt_started(void) { return true; }
const char *board_codec_state(void) { return ""; }
const char *net_ip(void) { return ip; }
const char *net_ssid(void) { return "QEMU"; }
bool net_has_creds(void) { return true; }
bool net_updating(void) { return false; }
bool net_update_start(void) { return true; }
net_result_t net_up(uint32_t ms) { return ip[0] ? NET_OK : NET_UNREACHABLE; }
void net_announce_old(void) {}
void replay_net_watch(void) {}
void replay_net_used(void) {}
void replay_net_hold(uint32_t ms) { holds++; }
bool replay_key_set(const char *k) { strlcpy(rf_key, k, sizeof rf_key); return true; }
void replay_key_check(void) {}
const char *replay_key_text(void) { return rf_key[0] ? "enregistrée" : "absente"; }
void majnet_prove(void) {}

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const ip_event_got_ip_t *e = data;
    snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
    xSemaphoreGive(have_ip);
}

static void network(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *nif = esp_netif_new(&nc);
    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.autonego_timeout_ms = 100;
    phy_cfg.reset_gpio_num = -1;
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mac_cfg), esp_eth_phy_new_generic(&phy_cfg));
    esp_eth_handle_t eth;
    ESP_ERROR_CHECK(esp_eth_driver_install(&cfg, &eth));
    ESP_ERROR_CHECK(esp_netif_attach(nif, esp_eth_new_netif_glue(eth)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL);
    ESP_ERROR_CHECK(esp_eth_start(eth));
    if (!xSemaphoreTake(have_ip, pdMS_TO_TICKS(20000)))
        printf("ÉCHEC  pas d'adresse IP\n");
}

void app_main(void)
{
    have_ip = xSemaphoreCreateBinary();
    to_radio = xQueueCreate(16, BL_MSG_MAX);
    nvs_flash_init();
    printf("\n== banc de la page de configuration ==\n");
    xTaskCreate(radio_task, "radio", 4096, NULL, 4, NULL);
    network();
    printf("adresse %s\n", ip);
    if (!update_web_start() || !update_web_on()) {
        printf("ÉCHEC  le serveur ne démarre pas\n");
        vTaskDelay(portMAX_DELAY);
    }
    printf("PRÊT\n");
    /* Compte rendu régulier : anomalies vues d'ici, marge de la pile du serveur, mémoire. essai.sh lit
     * la dernière ligne « bilan ». Une ligne « radio ancienne » sur la console fait taire la radio. */
    for (int s = 0;; s++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        radio_old = s >= 0 && cat[SLOTS - 1].used && !strcmp(cat[SLOTS - 1].name, "radio ancienne");
        TaskHandle_t h = xTaskGetHandle("httpd");
        printf("bilan : %d anomalie(s), pile du serveur %u octets de marge, mémoire libre au plus bas %u, gardes %d\n", fails,
               h ? (unsigned)uxTaskGetStackHighWaterMark(h) : 0, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               holds);
    }
}
