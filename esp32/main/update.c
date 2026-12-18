#include "update.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"
#include "btlink_proto.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_attr.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fw_stage.h"
#include "link.h"
#include "net.h"
#include "sdkconfig.h"

static const char *TAG = "maj";

#define BLOCK 4096

static bool on;
static char key[24];             /* clé de la session : mot de passe du point d'accès et des envois */

/* Entrée en mode mise à jour par un redémarrage : le Wi-Fi démarre alors sur un modem où le
 * Bluetooth n'a jamais été allumé, au lieu de le démonter pendant qu'un téléphone est connecté.
 * Ces deux variables survivent au redémarrage logiciel (mémoire RTC non initialisée). */
#define BOOT_MAGIC 0x4D414A31u   /* « MAJ1 » */
static RTC_NOINIT_ATTR uint32_t boot_magic;
static RTC_NOINIT_ATTR char boot_key[sizeof key];

static void confirm_now(void);
static httpd_handle_t server;

/* Avancement, lu par la page web */
static struct {
    const char *what;
    uint32_t done, total;
    char msg[96];
} prog = {.what = ""};

extern const char page_html_start[] asm("_binary_page_html_start");
extern const char page_html_end[] asm("_binary_page_html_end");

/* ---------------------------------------------------------------- serveur web */

static esp_err_t reply(httpd_req_t *req, const char *status, const char *text)
{
    snprintf(prog.msg, sizeof prog.msg, "%s", text);
    ESP_LOGI(TAG, "%s : %s", req->uri, text);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, text);
}

/* Les envois ne sont acceptés qu'avec la clé affichée sur l'écran de la radio */
static bool authorized(httpd_req_t *req)
{
    char k[sizeof key] = "";
    return httpd_req_get_hdr_value_str(req, "X-Update-Key", k, sizeof k) == ESP_OK && key[0] && !strcmp(k, key);
}

/* Lit exactement `want` octets du corps de la requête */
static bool recv_full(httpd_req_t *req, uint8_t *buf, size_t want)
{
    size_t got = 0;
    int idle = 0;
    while (got < want) {
        int n = httpd_req_recv(req, (char *)buf + got, want - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++idle < 4)
            continue;
        if (n <= 0)
            return false;
        idle = 0;
        got += (size_t)n;
    }
    return true;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t page_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page_html_start, page_html_end - page_html_start);
}

static esp_err_t status_get(httpd_req_t *req)
{
    char json[320];
    snprintf(json, sizeof json,
             "{\"modem\":\"%s\",\"lien\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"quoi\":\"%s\",\"fait\":%lu,\"total\":%lu,\"msg\":\"%s\"}",
             esp_app_get_description()->version, link_is_up() ? "true" : "false", net_ssid(), net_ip(), prog.what,
             (unsigned long)(prog.what[0] == 'r' ? link_file_done() : prog.done), (unsigned long)prog.total, prog.msg);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

/* Micrologiciel du modem : écrit dans la zone de rechange, puis redémarrage */
static esp_err_t esp32_post(httpd_req_t *req)
{
    if (!authorized(req))
        return reply(req, "403 Forbidden", "Clé absente ou fausse.");
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    size_t total = req->content_len;
    if (!part || total < 0x8000 || total > part->size)
        return reply(req, "400 Bad Request", "Taille de fichier inattendue pour le modem.");
    uint8_t *buf = malloc(BLOCK);
    esp_ota_handle_t ota = 0;
    const char *err = NULL;
    prog.what = "modem";
    prog.done = 0;
    prog.total = total;
    for (size_t got = 0; !err && got < total;) {
        size_t n = total - got < BLOCK ? total - got : BLOCK;
        if (!buf || !recv_full(req, buf, n)) {
            err = "Réception interrompue.";
        } else if (got == 0) {
            /* Premier bloc : est-ce bien un micrologiciel de ce modem ? */
            const esp_app_desc_t *d =
                (const esp_app_desc_t *)(buf + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t));
            if (d->magic_word != ESP_APP_DESC_MAGIC_WORD ||
                strncmp(d->project_name, esp_app_get_description()->project_name, sizeof d->project_name))
                err = "Ce fichier n'est pas un micrologiciel du modem.";
            else if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK)
                err = "Écriture impossible.";
        }
        if (!err && esp_ota_write(ota, buf, n) != ESP_OK)
            err = "Écriture impossible.";
        got += n;
        prog.done = got;
    }
    free(buf);
    if (err) {
        if (ota)
            esp_ota_abort(ota);
        return reply(req, "400 Bad Request", err);
    }
    if (esp_ota_end(ota) != ESP_OK)
        return reply(req, "400 Bad Request", "Fichier refusé : image abîmée.");
    if (esp_ota_set_boot_partition(part) != ESP_OK)
        return reply(req, "500 Internal Server Error", "Activation impossible.");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return reply(req, "200 OK", "Modem mis à jour. Il redémarre ; la radio relance le mode mise à jour.");
}

/* Micrologiciel de la radio : passé au STM32 par la liaison, qui le range et l'installe */
static esp_err_t radio_post(httpd_req_t *req)
{
    if (!authorized(req))
        return reply(req, "403 Forbidden", "Clé absente ou fausse.");
    size_t total = req->content_len;
    if (total < BLOCK || total > FW_APP_MAX)
        return reply(req, "400 Bad Request", "Taille de fichier inattendue pour la radio.");
    uint8_t *buf = malloc(BLOCK);
    const char *err = NULL;
    uint32_t crc = 0;
    bool begun = false;
    prog.what = "radio";
    prog.done = 0;
    prog.total = total;
    for (size_t got = 0; !err && got < total;) {
        size_t n = total - got < BLOCK ? total - got : BLOCK;
        if (!buf || !recv_full(req, buf, n)) {
            err = "Réception interrompue.";
        } else if (got == 0) {
            if (!fw_image_plausible(buf)) {
                err = "Ce fichier n'est pas un micrologiciel de la radio.";
            } else {
                esp_err_t e = link_file_begin(total);
                begun = e == ESP_OK;
                if (e == ESP_ERR_INVALID_STATE)
                    err = "La radio n'est pas reliée au modem.";
                else if (e != ESP_OK)
                    err = "La radio refuse ou ne répond pas.";
            }
        }
        if (!err) {
            crc = bl_crc32(crc, buf, n);
            if (link_file_write(buf, n) != ESP_OK)
                err = "La radio a cessé de prendre les données.";
        }
        got += n;
    }
    free(buf);
    if (!err && link_file_end(crc) != ESP_OK)
        err = "La radio a refusé le fichier.";
    if (err) {
        if (begun)
            link_file_abort();
        char text[96];
        const char *why = link_file_error();
        snprintf(text, sizeof text, "%s%s%s", err, why[0] ? " " : "", why);
        return reply(req, "400 Bad Request", text);
    }
    return reply(req, "200 OK", "Fichier vérifié par la radio. Elle redémarre et l'installe (une vingtaine de secondes).");
}

/* Décode en place une valeur de formulaire (« %xx » et « + ») */
static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '+') {
            *o++ = ' ';
        } else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hex[3] = {s[1], s[2], 0};
            *o++ = (char)strtol(hex, NULL, 16);
            s += 2;
        } else {
            *o++ = *s;
        }
    }
    *o = 0;
}

static esp_err_t wifi_post(httpd_req_t *req)
{
    if (!authorized(req))
        return reply(req, "403 Forbidden", "Clé absente ou fausse.");
    char body[256] = "", ssid[100] = "", pass[200] = "";
    if (req->content_len >= sizeof body || !recv_full(req, (uint8_t *)body, req->content_len))
        return reply(req, "400 Bad Request", "Formulaire illisible.");
    httpd_query_key_value(body, "ssid", ssid, sizeof ssid);
    httpd_query_key_value(body, "pass", pass, sizeof pass);
    url_decode(ssid);
    url_decode(pass);
    if (!ssid[0] || strlen(ssid) > 32 || strlen(pass) > 64)
        return reply(req, "400 Bad Request", "Nom de réseau ou mot de passe trop long ou vide.");
    if (!net_creds_save(ssid, pass))
        return reply(req, "500 Internal Server Error", "Enregistrement impossible.");
    net_connect();
    return reply(req, "200 OK", "Réseau enregistré. La radio affichera l'adresse une fois relié.");
}

static void server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;
    cfg.lru_purge_enable = true;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "serveur web : démarrage impossible");
        return;
    }
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_get},
        {.uri = "/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/esp32", .method = HTTP_POST, .handler = esp32_post},
        {.uri = "/radio", .method = HTTP_POST, .handler = radio_post},
        {.uri = "/wifi", .method = HTTP_POST, .handler = wifi_post},
    };
    for (unsigned i = 0; i < sizeof uris / sizeof uris[0]; i++)
        httpd_register_uri_handler(server, &uris[i]);
}

/* ---------------------------------------------------------------- mode mise à jour */

static void update_start(const char *k)
{
    if (strlen(k) < 8 || strlen(k) >= sizeof key) {
        link_event("ERR UPDATE cle de 8 a 23 caracteres");
        return;
    }
    snprintf(key, sizeof key, "%s", k);
    if (on) {
        link_event("UPDATE AP %s 192.168.4.1", CONFIG_BTLINK_UPDATE_SSID);
        if (net_ip()[0])
            link_event("UPDATE STA %s", net_ip());
        return;
    }
    /* En mode mise à jour, le Wi-Fi tourne sans le Bluetooth : toute la radio et toute la mémoire
     * vont au transfert. (En replay, les deux tournent ensemble : net.c.) Bluetooth allumé : on redémarre, et
     * update_boot() reprend ici sur un modem neuf. « UPDATE OFF » redémarre de même vers le
     * Bluetooth. */
    if (bt_is_on()) {
        ESP_LOGI(TAG, "redémarrage vers le mode mise à jour");
        confirm_now();
        boot_magic = BOOT_MAGIC;
        memcpy(boot_key, key, sizeof boot_key);
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }

    esp_err_t e = net_init("UPDATE") ? ESP_OK : ESP_FAIL;
    wifi_config_t ap = {.ap = {.max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK, .channel = 6}};
    snprintf((char *)ap.ap.ssid, sizeof ap.ap.ssid, "%s", CONFIG_BTLINK_UPDATE_SSID);
    snprintf((char *)ap.ap.password, sizeof ap.ap.password, "%s", key);
    if (e == ESP_OK)
        e = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (e == ESP_OK)
        e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (e == ESP_OK)
        e = esp_wifi_start();
    if (e != ESP_OK) {
        link_event("ERR UPDATE wifi %s", esp_err_to_name(e));
        return;
    }
    server_start();
    on = true;
    ESP_LOGI(TAG, "mode mise à jour : point d'accès %s, page http://192.168.4.1", CONFIG_BTLINK_UPDATE_SSID);
    link_event("UPDATE AP %s 192.168.4.1", CONFIG_BTLINK_UPDATE_SSID);
}

bool update_command(const char *cmd)
{
    if (!strncmp(cmd, "UPDATE ON ", 10)) {
        update_start(cmd + 10);
    } else if (!strcmp(cmd, "UPDATE OFF")) {
        /* La radio l'envoie aussi à chaque établissement de la liaison quand elle n'est pas en
         * mode mise à jour : si elle a redémarré, le modem ne reste pas en Wi-Fi. */
        if (on) {
            link_event("UPDATE OFF");
            confirm_now();
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
    } else if (!strncmp(cmd, "WIFI ", 5)) {
        /* « WIFI <nom> <mot de passe> » : nom sans espace ; « WIFI - » oublie le réseau */
        char ssid[33] = "";
        const char *sp = strchr(cmd + 5, ' ');
        size_t n = sp ? (size_t)(sp - (cmd + 5)) : strlen(cmd + 5);
        if (n >= sizeof ssid)
            n = sizeof ssid - 1;
        memcpy(ssid, cmd + 5, n);
        bool forget = !strcmp(ssid, "-");
        if (net_creds_save(forget ? "" : ssid, sp && !forget ? sp + 1 : "")) {
            link_event(forget ? "WIFI oublie" : "WIFI enregistre %s", ssid);
            if (!on)
                net_down();   /* replay : le prochain usage prendra le nouveau réseau */
            else if (!forget)
                net_connect();
        } else {
            link_event("ERR WIFI");
        }
    } else {
        return false;
    }
    return true;
}

bool update_boot(void)
{
    if (boot_magic != BOOT_MAGIC)
        return false;
    boot_magic = 0;
    boot_key[sizeof boot_key - 1] = 0;
    update_start(boot_key);
    return on;
}

/* Avant un redémarrage voulu : une version en attente de confirmation qui redémarre serait
 * abandonnée par le chargeur. Si la liaison marche, on la confirme d'abord. */
static void confirm_now(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
        state != ESP_OTA_IMG_PENDING_VERIFY)
        return;
    for (int i = 0; i < 30 && !link_is_up(); i++)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (link_is_up())
        esp_ota_mark_app_valid_cancel_rollback();
}

static void confirm_task(void *arg)
{
    /* La nouvelle version doit au moins savoir parler à la radio : c'est par là que se relance
     * une mise à jour. Sinon, retour à l'ancienne. */
    for (int i = 0; i < 90 && !link_is_up(); i++)
        vTaskDelay(pdMS_TO_TICKS(1000));
    esp_ota_img_states_t state = ESP_OTA_IMG_VALID;
    esp_ota_get_state_partition(esp_ota_get_running_partition(), &state);
    if (state != ESP_OTA_IMG_PENDING_VERIFY) {
        /* déjà confirmée par confirm_now() */
    } else if (link_is_up()) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "nouvelle version confirmée");
        link_event("UPDATE MODEM OK %s", esp_app_get_description()->version);
    } else {
        ESP_LOGE(TAG, "pas de liaison avec la radio : retour à la version précédente");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
    vTaskDelete(NULL);
}

void update_confirm_boot(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY)
        xTaskCreate(confirm_task, "confirm", 3072, NULL, 3, NULL);
}
