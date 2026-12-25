/* Modem Bluetooth du radio-réveil (ESP32-Audio-Kit V2.2).
 *
 * L'ESP32 est l'esclave SPI du STM32H747 de la radio : il reçoit ses commandes et lui renvoie
 * des événements, dans les paquets décrits par firmware/App/bt/btlink_proto.h, qui portent aussi
 * le son. Il donne à la radio le Bluetooth (bt.c), l'écoute en replay par le Wi-Fi (replay.c) et
 * la mise à jour sans fil (update.c) ; le réseau Wi-Fi se règle sur l'écran de la radio (wifi.c).
 * Étude : docs/BLUETOOTH_ESP32.md.
 *
 * Boîtier fermé, tout ce que le modem peut encore recevoir passe par la liaison avec la radio et par
 * son mode mise à jour. Le démarrage est donc fait pour les atteindre quoi qu'il arrive : une mémoire
 * des réglages illisible, une mémoire externe en panne ou un Bluetooth qui plante en boucle ne doivent
 * pas l'en empêcher.
 */
#include <string.h>

#include "audio.h"
#include "board.h"
#include "bt.h"
#include "btlink_proto.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "majnet.h"
#include "mbedtls/platform.h"
#include "net.h"
#include "nvs_flash.h"
#include "replay.h"
#include "traces.h"
#include "update.h"
#include "wifi.h"
#include "sdkconfig.h"

#ifndef CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC
#error "sdkconfig périmé (CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC manque) : supprimez esp32/sdkconfig et recompilez"
#endif

static const char *TAG = "main";

/* ---------------------------------------------------------------- mémoire externe */

static bool ext_ram_ok;

/* La mémoire externe (PSRAM) n'est plus contrôlée par ESP-IDF au démarrage : son contrôle arrête le
 * modem pour toujours si elle est en panne. On l'essaie ici, et on s'en passe si elle ne tient pas. */
static void ext_ram_check(void)
{
    const size_t n = 64 * 1024 / sizeof(uint32_t);
    uint32_t *p = heap_caps_malloc(n * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        ESP_LOGW(TAG, "pas de mémoire externe : pas de replay, le reste fonctionne");
        return;
    }
    bool ok = true;
    for (int pass = 0; pass < 2 && ok; pass++) {
        uint32_t seed = pass ? 0xA5A5A5A5u : 0x5A5A5A5Au;
        for (size_t i = 0; i < n; i++)
            p[i] = seed ^ (uint32_t)(i * 2654435761u);
        for (size_t i = 0; i < n && ok; i++)
            ok = p[i] == (seed ^ (uint32_t)(i * 2654435761u));
    }
    heap_caps_free(p);
    ext_ram_ok = ok;
    if (!ok)
        ESP_LOGE(TAG, "mémoire externe défaillante : elle n'est pas utilisée");
}

/* mbedTLS (HTTPS du replay, mais aussi le WPA2 du Wi-Fi, donc le mode mise à jour) : en mémoire
 * externe de préférence, pour laisser l'interne au Bluetooth, et en mémoire interne à défaut. */
static void *tls_calloc(size_t n, size_t size)
{
    if (ext_ram_ok)
        return heap_caps_calloc_prefer(n, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

/* ---------------------------------------------------------------- arrêts répétés */

/* Arrêts sur erreur consécutifs (assertion, chien de garde). Mémoire RTC : gardée d'un redémarrage
 * logiciel à l'autre, perdue quand la radio coupe le modem. Au troisième, le Bluetooth n'est pas
 * rallumé : la liaison et le mode mise à jour restent ainsi joignables pour corriger le défaut. */
#define CRASH_MAGIC 0x43524153u
#define CRASH_MAX 3u
static RTC_NOINIT_ATTR uint32_t crash_magic, crash_count;

static void healthy(void *arg)
{
    crash_count = 0;
}

static bool crash_loop(void)
{
    esp_reset_reason_t why = esp_reset_reason();
    bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    if (crash_magic != CRASH_MAGIC || !crashed)
        crash_count = 0;
    crash_magic = CRASH_MAGIC;
    if (crashed)
        crash_count++;
    /* deux minutes sans arrêt : le compteur repart de zéro */
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = {.callback = healthy, .name = "sain"};
    if (esp_timer_create(&a, &t) == ESP_OK)
        esp_timer_start_once(t, 120ull * 1000000);
    return crash_count >= CRASH_MAX;
}

/* ---------------------------------------------------------------- démarrage */

/* Mémoire des réglages (appairages, enceinte choisie, réseau Wi-Fi, clé du replay). Une erreur ne
 * doit pas arrêter le modem : on réessaie, on l'efface au besoin, et on continue sans elle sinon. */
static bool nvs_start(void)
{
    esp_err_t e = nvs_flash_init();
    if (e != ESP_OK && e != ESP_ERR_NVS_NO_FREE_PAGES && e != ESP_ERR_NVS_NEW_VERSION_FOUND) {
        vTaskDelay(pdMS_TO_TICKS(100));
        e = nvs_flash_init();     /* erreur passagère ? */
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "mémoire des réglages illisible (%s) : effacée", esp_err_to_name(e));
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    if (e != ESP_OK)
        ESP_LOGE(TAG, "mémoire des réglages inutilisable (%s) : pas de Bluetooth", esp_err_to_name(e));
    return e == ESP_OK;
}

void app_main(void)
{
    traces_init();              /* avant la première trace : elles vont toutes au journal du poste */
    ESP_LOGI(TAG, "modem Bluetooth du radio-réveil, version %s", esp_app_get_description()->version);
    board_codec_sleep();        /* le codec audio de la carte ne sert pas : éteint tout de suite */
    bool nvs = nvs_start();
    if (!nvs)
        net_no_nvs();
    ext_ram_check();
    mbedtls_platform_set_calloc_free(tls_calloc, heap_caps_free);
    bool unstable = crash_loop();

    audio_init();
    link_init();
    replay_init();
    /* Version reçue à l'instant, à l'essai : ni Bluetooth ni redémarrage avant qu'elle ait fait ses
     * preuves (update.c). Sinon, redémarrage demandé pour une mise à jour : Wi-Fi, pas de Bluetooth. */
    bool updating = update_trial_boot() || update_boot();
    if (!nvs) {
        link_event("ERR NVS");                 /* BTstack range ses appairages en NVS : il s'arrêterait */
    } else if (unstable && !updating) {
        ESP_LOGE(TAG, "%u arrêts sur erreur de suite : Bluetooth laissé éteint", (unsigned)crash_count);
        link_event("ERR BT arrets repetes");
    } else if (!updating) {
#ifdef CONFIG_BTLINK_BT_AUTOSTART
        bt_command("BT ON");
#endif
    }
    bool bt_allowed = nvs && !unstable;

    char cmd[BL_MSG_MAX + 1];
    for (;;) {
        link_wait_command(cmd);
        /* Réponses de la radio à la page au sujet du journal : elles ne s'y écrivent pas, chaque
         * lecture y ajouterait des lignes */
        if (traces_command(cmd))
            continue;
        /* un mot de passe ou une clé ne sont pas écrits dans les traces */
        ESP_LOGI(TAG, "commande : %s", !strncmp(cmd, "WSET ", 5) ? "WSET ..." : !strncmp(cmd, "RP KEY ", 7) ? "RP KEY ..."
                                       : !strncmp(cmd, "UPDATE ON ", 10) ? "UPDATE ON ..." : cmd);
        if (!strcmp(cmd, "HELLO"))
            link_hello();
        else if (update_command(cmd) || update_sons_command(cmd) || majnet_command(cmd) || replay_command(cmd) ||
                 wifi_command(cmd))
            ;
        else if (!bt_allowed && !strcmp(cmd, "BT ON"))
            link_event(nvs ? "ERR BT arrets repetes" : "ERR NVS");
        else if (!bt_command(cmd))
            link_event("ERR commande inconnue");
    }
}
