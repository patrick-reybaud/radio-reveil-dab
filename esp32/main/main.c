/* Modem Bluetooth du radio-réveil (ESP32-Audio-Kit V2.2).
 *
 * L'ESP32 est l'esclave SPI du STM32H747 de la radio : il reçoit ses commandes et lui renvoie
 * des événements, dans les paquets décrits par firmware/App/bt/btlink_proto.h, qui portent aussi
 * le son. Il donne à la radio le Bluetooth (bt.c), l'écoute en replay par le Wi-Fi (replay.c) et
 * la mise à jour sans fil (update.c). Étude : docs/BLUETOOTH_ESP32.md.
 */
#include <string.h>

#include "audio.h"
#include "bt.h"
#include "btlink_proto.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "link.h"
#include "nvs_flash.h"
#include "replay.h"
#include "update.h"
#include "sdkconfig.h"

static const char *TAG = "main";

void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);

    ESP_LOGI(TAG, "modem Bluetooth du radio-réveil, version %s", esp_app_get_description()->version);
    audio_init();
    link_init();
    replay_init();
    update_confirm_boot();
    /* Redémarrage demandé pour une mise à jour : Wi-Fi, pas de Bluetooth */
    bool updating = update_boot();
#ifdef CONFIG_BTLINK_BT_AUTOSTART
    if (!updating)
        bt_command("BT ON");
#endif
    (void)updating;

    char cmd[BL_MSG_MAX + 1];
    for (;;) {
        link_wait_command(cmd);
        /* un mot de passe ou une clé ne sont pas écrits dans les traces */
        ESP_LOGI(TAG, "commande : %s", !strncmp(cmd, "WIFI ", 5) ? "WIFI ..." : !strncmp(cmd, "RP KEY ", 7) ? "RP KEY ..." : cmd);
        if (!strcmp(cmd, "HELLO"))
            link_hello();
        else if (!update_command(cmd) && !replay_command(cmd) && !bt_command(cmd))
            link_event("ERR commande inconnue");
    }
}
