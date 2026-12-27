/* Banc d'essai : le vrai code de mise à jour du module (majnet.c, majfiche.c, update.c, trial.c) sur un
 * ESP32 émulé, relié à Internet par la carte réseau de QEMU, face au vrai GitHub. Ce fichier tient
 * lieu du reste du module : liaison avec la radio, Wi-Fi, Bluetooth, codec. La radio simulée reçoit le
 * fichier comme la vraie, et contrôle son CRC-32.
 *
 * Déroulement : recherche, fichier de la radio, refus d'une version déjà en place, puis fichier du
 * module. Le module redémarre alors sur ce fichier : c'est le vrai micrologiciel publié, que QEMU ne
 * sait faire tourner qu'en partie. */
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
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "fw_stage.h"
#include "link.h"
#include "majnet.h"
#include "memoire.h"
#include "net.h"
#include "nvs_flash.h"
#include "replay.h"
#include "update.h"

static SemaphoreHandle_t answered;
static char last[BL_MSG_MAX], radio_version[12], module_version[12];
static int fails;
#define CHECK(c) do { bool ok_ = (c); printf("%s %s\n", ok_ ? "BON   " : "ÉCHEC ", #c); fails += !ok_; } while (0)

/* ---------------------------------------------------------------- la radio */

static uint32_t rx_size, rx_got, rx_crc;
static int rx_files;

void link_event(const char *fmt, ...)
{
    char m[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    printf("   radio ← %s%s\n", m, n >= BL_MSG_MAX ? "   (TROP LONG)" : "");
    fails += n >= BL_MSG_MAX;
    sscanf(m, "MAJ R %11s", radio_version);
    sscanf(m, "MAJ M %11s", module_version);
    if (!strcmp(m, "MAJ OK") || !strncmp(m, "MAJ ERR", 7) || !strncmp(m, "MAJ DONE", 8) || !strcmp(m, "RADIO OK")) {
        strlcpy(last, m, sizeof last);
        xSemaphoreGive(answered);
    }
}
bool link_event_room(unsigned n) { return true; }
bool link_is_up(void) { return true; }
esp_err_t link_file_begin(uint32_t size)
{
    printf("   radio : « FILE BEGIN %lu », effacement de sa flash\n", (unsigned long)size);
    vTaskDelay(pdMS_TO_TICKS(3000));         /* la vraie met plusieurs secondes */
    rx_size = size;
    rx_got = rx_crc = 0;
    return ESP_OK;
}
esp_err_t link_file_write(const uint8_t *d, size_t n)
{
    rx_crc = bl_crc32(rx_crc, d, n);
    rx_got += n;
    return ESP_OK;
}
esp_err_t link_file_end(uint32_t crc)
{
    bool ok = rx_got == rx_size && crc == rx_crc;
    printf("   radio : %lu octets sur %lu, CRC %s\n", (unsigned long)rx_got, (unsigned long)rx_size, ok ? "bon" : "FAUX");
    rx_files += ok;
    link_event(ok ? "RADIO OK" : "MAJ ERR RADIO");
    return ok ? ESP_OK : ESP_FAIL;
}
/* les sons de l'utilisateur ne sont pas de cet essai (tests/pageqemu) */
esp_err_t link_file_begin_sound(uint32_t size) { return ESP_ERR_TIMEOUT; }
void link_file_abort(void) { printf("   radio : « FILE ABORT »\n"); }
const char *link_file_error(void) { return ""; }
uint32_t link_file_done(void) { return rx_got; }

/* ---------------------------------------------------------------- le reste du module */

static char ip[16];
static SemaphoreHandle_t have_ip;
static bool updating;
bool bt_started(void) { return false; }
bool bt_is_on(void) { return false; }
int bt_speaker_volume(void) { return -1; }      /* (synchro.c, module 0.17.1) pas d'enceinte dans ce banc */
uint32_t replay_net_hold_left(void) { return 0; }
const char *board_codec_state(void) { return ""; }
/* (update.c, module 0.18.0) pas de micros dans ce banc : aucune écoute à donner */
size_t micro_wav_size(void) { return 0; }
size_t micro_wav_read(size_t pos, uint8_t *out, size_t max) { (void)pos, (void)out, (void)max; return 0; }
const char *net_ip(void) { return ip; }
const char *net_ssid(void) { return "QEMU"; }
bool net_has_creds(void) { return true; }
bool net_updating(void) { return updating; }
bool net_update_start(void) { return updating = true; }
net_result_t net_up(uint32_t ms) { return ip[0] ? NET_OK : NET_UNREACHABLE; }
void net_announce_old(void) {}
void replay_net_watch(void) {}
void replay_net_used(void) {}
void replay_net_hold(uint32_t ms) {}
bool replay_key_set(const char *k) { return true; }
void replay_key_check(void) {}
const char *replay_key_text(void) { return "absente"; }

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

static const char *ask(const char *cmd, uint32_t s)
{
    printf("-- %s\n", cmd);
    last[0] = 0;
    xSemaphoreTake(answered, 0);
    TickType_t t0 = xTaskGetTickCount();
    majnet_command(cmd);
    bool ok = xSemaphoreTake(answered, pdMS_TO_TICKS(s * 1000));
    printf("   %s en %lu ms ; mémoire interne libre, au plus bas : %u octets ; pile « maj » : %u octets de marge\n",
           ok ? last : "pas de réponse", (unsigned long)pdTICKS_TO_MS(xTaskGetTickCount() - t0),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           xTaskGetHandle("maj") ? (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("maj")) : 0);
    vTaskDelay(pdMS_TO_TICKS(500));          /* la tâche se libère juste après sa réponse */
    return last;
}

/* La preuve ne répond pas à la radio : seule sa trace dit qu'elle a échoué */
static volatile bool proof_failed;
static int watch_log(const char *fmt, va_list ap)
{
    if (strstr(fmt, "preuve par GitHub"))
        proof_failed = true;
    return vprintf(fmt, ap);
}

void app_main(void)
{
    answered = xSemaphoreCreateBinary();
    have_ip = xSemaphoreCreateBinary();
    nvs_flash_init();
    memoire_init();
    esp_log_set_vprintf(watch_log);
    printf("\n== banc de mise à jour par GitHub ==\n");
    network();
    printf("adresse %s\n", ip);

    CHECK(!strcmp(ask("MAJ CHECK", 90), "MAJ OK"));
    CHECK(radio_version[0] && module_version[0]);
    CHECK(!strcmp(ask("MAJ GET R 0.1.0", 10), "MAJ ERR MODE"));      /* hors du mode mise à jour */
    update_command("UPDATE ON 1234567890");
    CHECK(update_mode_on());
    char cmd[32];
    snprintf(cmd, sizeof cmd, "MAJ GET R %s", radio_version);
    CHECK(!strcmp(ask(cmd, 90), "MAJ ERR OLD"));
    CHECK(!strcmp(ask("MAJ GET R 99.0.0", 90), "MAJ ERR OLD"));      /* jamais vers une version plus ancienne */
    CHECK(!strcmp(ask("MAJ GET R 0.1.0", 300), "RADIO OK") && rx_files == 1);
    printf("-- preuve d'une version à l'essai\n");
    majnet_prove();
    while (!strcmp(ask("MAJ CHECK", 90), "MAJ ERR BUSY"))            /* refusée tant que la preuve dure */
        ;
    CHECK(!proof_failed);
    CHECK(!strcmp(ask("MAJ GET M", 400), "MAJ DONE M"));
    printf("== %d échec(s) ; le module redémarre sur la version publiée ==\n", fails);
    vTaskDelay(portMAX_DELAY);
}
