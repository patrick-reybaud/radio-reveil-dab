#include "update.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"
#include "bug.h"
#include "btlink_proto.h"
#include "board.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_attr.h"
#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fw_stage.h"
#include "https.h"
#include "link.h"
#include "majnet.h"
#include "memoire.h"
#include "micro.h"
#include "mbedtls/sha256.h"
#include "net.h"
#include "freertos/semphr.h"
#include "replay.h"
#include "sdkconfig.h"
#include "sonscat.h"
#include "synchro.h"
#include "tele.h"
#include "esp_wifi.h"
#include "traces.h"
#include "trial.h"

/* Sans cette option, ni l'application ni le chargeur de l'ESP32 ne savent revenir à l'ancienne
 * version : sdkconfig périmé (le supprimer après tout changement de sdkconfig.defaults). */
#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE manque : supprimez esp32/sdkconfig et recompilez"
#endif

static const char *TAG = "maj";

#define BLOCK 4096

static bool on;
static char key[24];             /* clé de la session, demandée par la page pour un micrologiciel */
#define WEB_HOLD_MS 900000u      /* hors mode mise à jour : Wi-Fi gardé un quart d'heure après le dernier usage de la page */

/* Entrée en mode mise à jour par un redémarrage : le Wi-Fi démarre alors sur un modem où le
 * Bluetooth n'a jamais été allumé, au lieu de le démonter pendant qu'un téléphone est connecté.
 * Ces deux variables survivent au redémarrage logiciel (mémoire RTC non initialisée). */
#define BOOT_MAGIC 0x4D414A31u   /* « MAJ1 » */
static RTC_NOINIT_ATTR uint32_t boot_magic;
static RTC_NOINIT_ATTR char boot_key[sizeof key];

static httpd_handle_t server;

/* Version à l'essai (trial.h) : une version du modem n'est gardée que si elle a retrouvé GitHub, ou si
 * quelqu'un a pu rouvrir la page avec elle, clé comprise */
static volatile bool trial;                       /* cette version n'est pas encore confirmée */
static volatile bool trial_client, trial_off, mode_failed;
static bool boot_no_rollback;                     /* le chargeur de l'ESP32 n'a pas le retour arrière */
static volatile bool uploaded;                    /* une version du modem vient d'être acceptée */
static volatile bool installing;                  /* un fichier arrive, par la page ou par GitHub */
#define REFUSED_MAGIC 0x52454631u                 /* « REF1 » : survit au redémarrage du retour */
static RTC_NOINIT_ATTR uint32_t refused_magic;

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

/* Hors mode mise à jour, la page tient le Wi-Fi allumé tant qu'on s'en sert (replay.h) */
static void web_used(void)
{
    if (!on)
        replay_net_hold(WEB_HOLD_MS);
}

/* Les sons du réveil et la clé Radio France se déposent sans la clé de la session : qui est sur le
 * réseau de la maison peut le faire. Deux contrôles restent, pour que ce ne soit le cas de personne
 * d'autre. L'en-tête « X-Tuner », que pose notre page : une page d'un autre site, ouverte dans le
 * même navigateur, ne peut pas l'ajouter sans que le navigateur nous demande d'abord un accord que
 * nous ne donnons pas. Et l'adresse demandée doit être la nôtre, en chiffres : pas un nom qu'un site
 * aurait fait pointer ici. */
static bool from_our_page(httpd_req_t *req)
{
    char v[8], host[48];
    size_t n = strlen(net_ip());
    return n && httpd_req_get_hdr_value_str(req, "X-Tuner", v, sizeof v) == ESP_OK &&
           httpd_req_get_hdr_value_str(req, "Host", host, sizeof host) == ESP_OK && !strncmp(host, net_ip(), n) &&
           (host[n] == 0 || host[n] == ':');
}

/* Lit et jette ce qui reste du corps d'une requête refusée : le navigateur peut alors lire la
 * réponse, au lieu de voir la connexion se fermer sous son envoi */
static void drain(httpd_req_t *req, size_t left)
{
    char *buf = malloc(1024);
    int idle = 0;
    while (buf && left) {
        int n = httpd_req_recv(req, buf, left < 1024 ? left : 1024);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++idle < 3)
            continue;
        if (n <= 0)
            break;
        idle = 0;
        left -= (size_t)n;
    }
    free(buf);
}

/* Un micrologiciel n'est accepté qu'avec la clé affichée sur l'écran de la radio */
static bool authorized(httpd_req_t *req)
{
    char k[sizeof key] = "";
    bool ok = httpd_req_get_hdr_value_str(req, "X-Update-Key", k, sizeof k) == ESP_OK && key[0] && !strcmp(k, key);
    if (ok)
        trial_client = true;    /* la preuve qu'attend une version à l'essai */
    return ok;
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
    web_used();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page_html_start, page_html_end - page_html_start - 1);    /* sans le zéro final d'EMBED_TXTFILES */
}

static esp_err_t status_get(httpd_req_t *req)
{
    char json[900], ssid[33], msg[sizeof prog.msg];
    web_used();
    /* La page envoie la clé dès qu'elle la connaît : c'est cette requête qui confirme une version à
     * l'essai. Sans clé, l'état reste lisible. */
    bool was_trial = trial, with_key = authorized(req);
    /* un nom de réseau ou un message ne doivent pas casser le JSON */
    snprintf(ssid, sizeof ssid, "%s", net_ssid());
    snprintf(msg, sizeof msg, "%s", prog.msg);
    for (char *p = ssid; *p; p++)
        if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20)
            *p = '?';
    for (char *p = msg; *p; p++)
        if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x20)
            *p = ' ';
    snprintf(json, sizeof json,
             "{\"modem\":\"%s\",\"codec\":\"%s\",\"rf\":\"%s\",\"gh\":\"%s\",\"depot\":\"" BUG_DEPOT "\",\"ticket\":%lu,\"maj\":%s,\"essai\":%s,\"cle\":%s,\"lien\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"quoi\":\"%s\",\"fait\":%lu,\"total\":%lu,\"msg\":\"%s\"}",
             esp_app_get_description()->version, board_codec_state(), replay_key_text(), bug_token_text(),
             (unsigned long)bug_last_number(), on ? "true" : "false",
             was_trial ? "true" : "false", with_key ? "true" : "false", link_is_up() ? "true" : "false", ssid, net_ip(),
             prog.what, (unsigned long)(prog.what[0] == 'm' ? prog.done : link_file_done()), (unsigned long)prog.total, msg);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

/* ---------------------------------------------------------------- installation d'un fichier */

/* Les fichiers viennent de la page web ou de GitHub (majnet.c) : un seul à la fois */
static portMUX_TYPE inst_mux = portMUX_INITIALIZER_UNLOCKED;

static bool install_take(const char *what, size_t total)
{
    bool ok;
    portENTER_CRITICAL(&inst_mux);
    ok = !installing;
    installing = true;
    portEXIT_CRITICAL(&inst_mux);
    if (ok) {
        prog.what = what;
        prog.done = 0;
        prog.total = total;
    }
    return ok;
}

static const char BUSY[] = "Un autre fichier est déjà en cours d'installation.";

static bool digest_ok(mbedtls_sha256_context *h, const uint8_t *sha256)
{
    uint8_t d[32];
    bool ok = mbedtls_sha256_finish(h, d) == 0 && (!sha256 || !memcmp(d, sha256, sizeof d));
    mbedtls_sha256_free(h);
    return ok;
}

const char *update_install_module(update_read_t rd, void *ctx, size_t total, const uint8_t *sha256, const char *version)
{
    if (uploaded)
        return "Une version vient d'être reçue : le modem redémarre.";
    if (trial)
        return "La version en place est encore à l'essai.";
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part || total < 0x8000 || total > part->size)
        return "Taille de fichier inattendue pour le modem.";
    if (!install_take("modem", total))
        return BUSY;
    if (uploaded) {              /* acceptée entre-temps par l'autre chemin : sa zone est activée */
        installing = false;
        return BUSY;
    }
    /* En mémoire interne : la flash s'écrit 32 octets à la fois depuis un tampon de mémoire externe */
    uint8_t *buf = heap_caps_malloc(BLOCK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    esp_ota_handle_t ota = 0;
    const char *err = NULL;
    mbedtls_sha256_context h;
    mbedtls_sha256_init(&h);
    mbedtls_sha256_starts(&h, 0);
    for (size_t got = 0; !err && got < total;) {
        size_t n = total - got < BLOCK ? total - got : BLOCK;
        if (!buf || !rd(ctx, buf, n)) {
            err = "Réception interrompue.";
        } else if (got == 0) {
            /* Premier bloc : est-ce bien un micrologiciel de ce modem ? */
            const esp_app_desc_t *d =
                (const esp_app_desc_t *)(buf + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t));
            if (d->magic_word != ESP_APP_DESC_MAGIC_WORD ||
                strncmp(d->project_name, esp_app_get_description()->project_name, sizeof d->project_name))
                err = "Ce fichier n'est pas un micrologiciel du modem.";
            else if (version && strncmp(d->version, version, sizeof d->version))
                err = "Ce fichier n'est pas de la version annoncée.";
            else if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK)
                err = "Écriture impossible.";
        }
        if (!err)
            mbedtls_sha256_update(&h, buf, n);
        if (!err && esp_ota_write(ota, buf, n) != ESP_OK)
            err = "Écriture impossible.";
        got += n;
        prog.done = got;
    }
    free(buf);
    /* L'empreinte avant d'activer : un fichier qui n'est pas celui de la fiche signée ne démarre jamais */
    if (!digest_ok(&h, sha256) && !err)
        err = "Le fichier reçu n'est pas celui qui a été publié.";
    if (err) {
        if (ota)
            esp_ota_abort(ota);
    } else if (esp_ota_end(ota) != ESP_OK) {
        err = "Fichier refusé : image abîmée.";
    } else if (esp_ota_set_boot_partition(part) != ESP_OK) {
        err = "Activation impossible.";
    } else {
        uploaded = true;    /* un second envoi réécrirait la zone qui vient d'être activée */
    }
    installing = false;
    return err;
}

const char *update_install_radio(update_read_t rd, void *ctx, size_t total, const uint8_t *sha256, const char *version)
{
    static char text[96];
    if (total < BLOCK || total > FW_APP_MAX)
        return "Taille de fichier inattendue pour la radio.";
    if (!install_take("radio", total))
        return BUSY;
    uint8_t *buf = malloc(BLOCK);
    const char *err = NULL;
    uint32_t crc = 0;
    bool begun = false;
    mbedtls_sha256_context h;
    mbedtls_sha256_init(&h);
    mbedtls_sha256_starts(&h, 0);
    for (size_t got = 0; !err && got < total;) {
        size_t n = total - got < BLOCK ? total - got : BLOCK;
        if (!buf || !rd(ctx, buf, n)) {
            err = "Réception interrompue.";
        } else if (got == 0) {
            const fw_info_t *i = (const fw_info_t *)(buf + FW_INFO_OFFSET);
            if (!fw_image_plausible(buf)) {
                err = "Ce fichier n'est pas un micrologiciel de la radio.";
            } else if (version && strncmp(i->version, version, sizeof i->version)) {
                err = "Ce fichier n'est pas de la version annoncée.";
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
            mbedtls_sha256_update(&h, buf, n);
            crc = bl_crc32(crc, buf, n);
            if (link_file_write(buf, n) != ESP_OK)
                err = "La radio a cessé de prendre les données.";
        }
        got += n;
    }
    free(buf);
    /* Sans « FILE END », la radio n'a rien à installer : l'empreinte se contrôle donc avant */
    if (!digest_ok(&h, sha256) && !err)
        err = "Le fichier reçu n'est pas celui qui a été publié.";
    if (!err && link_file_end(crc) != ESP_OK)
        err = "La radio a refusé le fichier.";
    if (err) {
        if (begun)
            link_file_abort();
        const char *why = link_file_error();
        snprintf(text, sizeof text, "%s%s%s", err, why[0] ? " " : "", why);
        err = text;
    }
    installing = false;
    return err;
}

/* ---------------------------------------------------------------- sons de l'utilisateur */

/* Liste des sons de la radio, redemandée à chaque fois que la page la veut : `sons_now` est la
 * dernière reçue. Les réponses de la radio arrivent par la tâche des commandes (update_sons_command),
 * la page attend dans celle du serveur. */
static sonscat_t sons_building, sons_now;
static SemaphoreHandle_t sons_sem;
static volatile int sons_reply;
static portMUX_TYPE sons_mux = portMUX_INITIALIZER_UNLOCKED;

bool update_sons_command(const char *cmd)
{
    int slot = -1;
    sonscat_result_t r = sonscat_command(&sons_building, cmd, &slot);
    if (r == SONSCAT_NOT_MINE)
        return false;
    if (r == SONSCAT_LIST_DONE) {
        portENTER_CRITICAL(&sons_mux);
        sons_now = sons_building;
        portEXIT_CRITICAL(&sons_mux);
        memset(&sons_building, 0, sizeof sons_building);
    }
    if (r != SONSCAT_MORE) {
        sons_reply = r;
        if (sons_sem)
            xSemaphoreGive(sons_sem);
    }
    return true;
}

/* Envoie une demande à la radio et attend sa réponse `a` ou `b`, au plus `ms`. Retourne la réponse,
 * 0 si elle n'est pas venue : radio non reliée, ou d'avant la version 0.14.0. */
static int sons_ask(const char *demand, int a, int b, uint32_t ms)
{
    if (!sons_sem || !link_is_up())
        return 0;
    xSemaphoreTake(sons_sem, 0);
    sons_reply = 0;
    link_event("%s", demand);
    TickType_t t0 = xTaskGetTickCount();
    while (sons_reply != a && sons_reply != b) {
        TickType_t el = xTaskGetTickCount() - t0;
        if (el >= pdMS_TO_TICKS(ms))
            return 0;
        xSemaphoreTake(sons_sem, pdMS_TO_TICKS(ms) - el);
    }
    return sons_reply;
}

static const char NO_SOUNDS[] = "Le poste ne répond pas pour les sons : il faut la version 0.14.0 de la radio, "
                                "et qu'elle soit allumée.";

/* Passe à la radio un MP3 reçu par la page. Retourne NULL, ou la cause du refus, à afficher.
 * `*taken` : octets du corps de la requête déjà lus. */
static const char *install_sound(httpd_req_t *req, const char *name, size_t *taken)
{
    static char text[160];
    static sonscat_t list;      /* hors de la pile ; un seul envoi à la fois (tâche du serveur) */
    size_t total = req->content_len;
    *taken = 0;
    if (!link_is_up())
        return "La radio n'est pas reliée au module.";
    if (!sons_ask("SON ?", SONSCAT_LIST_DONE, SONSCAT_LIST_DONE, 3000))
        return NO_SOUNDS;
    portENTER_CRITICAL(&sons_mux);
    list = sons_now;
    portEXIT_CRITICAL(&sons_mux);
    if (list.slots <= 0)
        return "La mémoire du poste ne répond pas.";
    if (total > list.max_bytes) {
        snprintf(text, sizeof text, "Fichier trop grand : %u Mo au plus par son.", (unsigned)(list.max_bytes >> 20));
        return text;
    }
    if (total < 2048)
        return "Fichier trop petit pour être une musique.";
    if (list.n >= list.slots)
        return sonscat_error_text("plein");
    if (sonscat_name_taken(&list, name))
        return sonscat_error_text("nom deja pris");
    if (!install_take("son", total))
        return BUSY;
    uint8_t *buf = malloc(BLOCK);
    const char *err = NULL;
    uint32_t crc = 0;
    link_event("SON NOM %s", name);
    esp_err_t e = buf ? link_file_begin_sound(total) : ESP_ERR_NO_MEM;
    bool begun = e == ESP_OK;
    if (e == ESP_FAIL)
        err = sonscat_error_text(link_file_error());
    else if (e != ESP_OK)
        err = "Le poste ne répond pas.";
    for (size_t got = 0; !err && got < total;) {
        size_t n = total - got < BLOCK ? total - got : BLOCK;
        if (!recv_full(req, buf, n)) {
            err = "Réception interrompue.";
        } else {
            crc = bl_crc32(crc, buf, n);
            e = link_file_write(buf, n);
            if (e != ESP_OK)
                err = e == ESP_FAIL ? sonscat_error_text(link_file_error()) : "Le poste a cessé de prendre les données.";
        }
        got += n;
        prog.done = *taken = got;
    }
    free(buf);
    if (!err && (e = link_file_end(crc)) != ESP_OK)
        err = e == ESP_FAIL ? sonscat_error_text(link_file_error()) : "Le poste n'a pas confirmé le fichier.";
    if (err && begun)
        link_file_abort();
    installing = false;
    return err;
}

bool update_installing(void)
{
    /* … ou un ticket part vers GitHub (bug.c) : le Wi-Fi ne doit pas être coupé non plus */
    return installing || bug_busy();
}

void update_restart(void)
{
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
}

bool update_mode_on(void)
{
    return on;
}

/* ---------------------------------------------------------------- fichiers envoyés par la page */

static bool page_read(void *ctx, uint8_t *buf, size_t want)
{
    return recv_full(ctx, buf, want);
}

static const char NO_UPDATE_MODE[] = "Lancez d'abord la mise à jour sans fil sur le poste (Réglages, onglet Infos) : "
                                     "la clé à donner s'affiche sur son écran.";

/* Micrologiciel du modem : écrit dans la zone de rechange, puis redémarrage */
static esp_err_t esp32_post(httpd_req_t *req)
{
    if (!on)
        return reply(req, "403 Forbidden", NO_UPDATE_MODE);
    if (!authorized(req))
        return reply(req, "403 Forbidden", "Clé absente ou fausse.");
    if (trial)
        return reply(req, "409 Conflict", "La version en place est encore à l'essai : elle vient d'être confirmée "
                                           "par cette requête, renvoyez le fichier.");
    const char *err = update_install_module(page_read, req, req->content_len, NULL, NULL);
    if (err)
        return reply(req, "400 Bad Request", err);
    update_restart();
    return reply(req, "200 OK", "Version reçue. Le modem redémarre dessus, à l'essai : gardez cette page ouverte, "
                                "elle la confirmera en le retrouvant.");
}

/* Micrologiciel de la radio : passé au STM32 par la liaison, qui le range et l'installe */
static esp_err_t radio_post(httpd_req_t *req)
{
    if (!on)
        return reply(req, "403 Forbidden", NO_UPDATE_MODE);
    if (!authorized(req))
        return reply(req, "403 Forbidden", "Clé absente ou fausse.");
    const char *err = update_install_radio(page_read, req, req->content_len, NULL, NULL);
    if (err)
        return reply(req, "400 Bad Request", err);
    return reply(req, "200 OK", "Fichier vérifié par la radio. Elle redémarre et l'installe (une vingtaine de secondes).");
}

/* Clé de l'Open API de Radio France (replay), collée dans la page : le corps de la requête est la
 * clé, rien d'autre. Un corps vide l'efface. Elle n'est jamais rendue, ni écrite dans les traces.
 * Sans la clé de la session depuis la version 0.13.0 : voir from_our_page(). */
static esp_err_t rpkey_post(httpd_req_t *req)
{
    web_used();
    if (!from_our_page(req))
        return reply(req, "403 Forbidden", "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.");
    char body[96] = "";
    if (req->content_len >= sizeof body || !recv_full(req, (uint8_t *)body, req->content_len))
        return reply(req, "400 Bad Request", "Clé illisible ou trop longue.");
    /* espaces et retours à la ligne pris avec la clé en la copiant */
    char *k = body, *end = body + strlen(body);
    while (*k && isspace((unsigned char)*k))
        k++;
    while (end > k && isspace((unsigned char)end[-1]))
        *--end = 0;
    if (!*k)
        return replay_key_set("") ? reply(req, "200 OK", "Clé Radio France effacée.")
                                  : reply(req, "500 Internal Server Error", "Effacement impossible.");
    size_t n = strlen(k);
    bool ok = n >= 8 && n <= 63;
    for (const char *p = k; *p && ok; p++)
        ok = isalnum((unsigned char)*p) || *p == '-' || *p == '_';
    if (!ok)
        return reply(req, "400 Bad Request", "Ce n'est pas une clé : 8 à 63 lettres, chiffres ou tirets.");
    if (!replay_key_set(k))
        return reply(req, "500 Internal Server Error", "Enregistrement impossible.");
    replay_key_check();
    return reply(req, "200 OK", "Clé Radio France enregistrée. Vérification en cours : son état s'affiche ci-dessus.");
}

/* Jeton d'accès GitHub, avec lequel le poste déclare un bug (bug.h), collé dans la page : le corps de
 * la requête est le jeton, rien d'autre. Un corps vide l'efface. Comme la clé Radio France, il n'est
 * jamais rendu ni écrit dans les traces, et se dépose sans la clé de la session : from_our_page(). */
static esp_err_t ghjeton_post(httpd_req_t *req)
{
    web_used();
    if (!from_our_page(req))
        return reply(req, "403 Forbidden", "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.");
    char body[280] = "";
    if (req->content_len >= sizeof body || !recv_full(req, (uint8_t *)body, req->content_len))
        return reply(req, "400 Bad Request", "Jeton illisible ou trop long.");
    char *k = body, *end = body + strlen(body);
    while (*k && isspace((unsigned char)*k))
        k++;
    while (end > k && isspace((unsigned char)end[-1]))
        *--end = 0;
    if (!*k)
        return bug_token_set("") ? reply(req, "200 OK", "Jeton GitHub effacé.")
                                 : reply(req, "500 Internal Server Error", "Effacement impossible.");
    size_t n = strlen(k);
    bool ok = n >= 20 && n <= 255;
    for (const char *p = k; *p && ok; p++)
        ok = isalnum((unsigned char)*p) || *p == '_';
    if (ok)
        ok = bug_token_set(k);
    else
        n = 0;
    memset(body, 0, sizeof body);    /* le jeton ne reste pas sur la pile du serveur */
    if (!n)
        return reply(req, "400 Bad Request", "Ce n'est pas un jeton GitHub : 20 à 255 lettres, chiffres ou tirets bas, "
                                             "comme « github_pat_… ».");
    if (!ok)
        return reply(req, "500 Internal Server Error", "Enregistrement impossible.");
    bug_token_check();
    return reply(req, "200 OK", "Jeton GitHub enregistré. Vérification en cours : son état s'affiche ci-dessus.");
}

/* Liste des sons du poste, pour la page */
static esp_err_t sons_get(httpd_req_t *req)
{
    static char json[SONSCAT_MAX * (2 * SONSCAT_NAME + 48) + 96];
    static sonscat_t list;
    web_used();
    bool ok = sons_ask("SON ?", SONSCAT_LIST_DONE, SONSCAT_LIST_DONE, 3000) != 0;
    portENTER_CRITICAL(&sons_mux);
    list = sons_now;
    portEXIT_CRITICAL(&sons_mux);
    sonscat_json(&list, ok, json, sizeof json);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

/* Un MP3 pour le réveil ou le minuteur : « POST /son?nom=<nom du fichier> », le corps est le fichier.
 * Sans clé : voir from_our_page(). La radio le range et le vérifie ; sa taille est limitée par elle. */
static esp_err_t son_post(httpd_req_t *req)
{
    char query[400] = "", raw[360] = "", decoded[360], name[SONSCAT_NAME];
    web_used();
    if (!from_our_page(req))
        return reply(req, "403 Forbidden", "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.");
    if (httpd_req_get_url_query_str(req, query, sizeof query) == ESP_OK)
        httpd_query_key_value(query, "nom", raw, sizeof raw);
    sonscat_url_decode(raw, decoded, sizeof decoded);
    sonscat_clean_name(decoded, name);
    size_t taken;
    const char *err = install_sound(req, name, &taken);
    web_used();
    if (err) {
        drain(req, req->content_len - taken);
        return reply(req, "400 Bad Request", err);
    }
    char text[160];
    snprintf(text, sizeof text, "« %s » est dans le poste : à choisir dans un réveil ou pour le minuteur.", name);
    return reply(req, "200 OK", text);
}

/* « POST /son/suppr?i=<emplacement> » */
static esp_err_t son_del_post(httpd_req_t *req)
{
    char query[32] = "", v[8] = "", demand[24];
    web_used();
    if (!from_our_page(req))
        return reply(req, "403 Forbidden", "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.");
    if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
        httpd_query_key_value(query, "i", v, sizeof v) != ESP_OK || v[0] < '0' || v[0] > '9')
        return reply(req, "400 Bad Request", "Quel son ?");
    snprintf(demand, sizeof demand, "SON DEL %d", atoi(v));
    int r = sons_ask(demand, SONSCAT_DEL_OK, SONSCAT_DEL_ERR, 4000);
    if (r == SONSCAT_DEL_OK)
        return reply(req, "200 OK", "Son supprimé. Un réveil qui le faisait sonner revient à la cloche.");
    return reply(req, r ? "500 Internal Server Error" : "504 Gateway Timeout", r ? "Le poste n'a pas pu le supprimer." : NO_SOUNDS);
}

/* ---------------------------------------------------------------- état et journal */

static const char NOT_OURS[] = "Requête refusée : ouvrez la page par l'adresse affichée sur le poste.";

static esp_err_t plain(httpd_req_t *req, const char *status, const char *text)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

/* État du module, de la radio et du journal, pour le tableau de bord de la page. Comme les sons et
 * la clé : sans clé de session, pour qui est sur le réseau de la maison (from_our_page). */
static esp_err_t etat_get(httpd_req_t *req)
{
    enum { JSON = 2600, POSTE = sizeof ((jrncat_etat_t *)0)->json };
    char ssid[80], rf[120], page[24] = "";
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    /* le temps de la réponse seulement, et hors de la mémoire interne (memoire.h) */
    char *json = malloc(JSON), *poste = malloc(POSTE);
    if (!json || !poste) {
        free(json);
        free(poste);
        return plain(req, "503 Service Unavailable", "Mémoire du module insuffisante pour l'instant.");
    }
    wifi_ap_record_t ap = {0};
    bool joined = net_ip()[0] && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    jrncat_json_str(ssid, sizeof ssid, net_ssid());
    jrncat_json_str(rf, sizeof rf, replay_key_text());
    if (!on)
        snprintf(page, sizeof page, ",\"page_min\":%u", (unsigned)((replay_net_hold_left() + 59999u) / 60000u));
    int n = snprintf(json, JSON,
                     "{\"module\":{\"version\":\"%s\",\"marche\":%lu,\"reset\":\"%s\",\"tas\":%u,\"tas_min\":%u,\"ext\":%u,"
                     "\"ssid\":%s,\"ip\":\"%s\",\"rssi\":%d,\"canal\":%d,\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\","
                     "\"bt\":%s,\"maj\":%s,\"lien\":%s,\"rf\":%s%s},\"poste\":",
                     esp_app_get_description()->version, (unsigned long)(esp_timer_get_time() / 1000000), traces_reset_text(),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ssid, net_ip(), joined ? ap.rssi : 0,
                     joined ? ap.primary : 0, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], bt_is_on() ? "true" : "false",
                     on ? "true" : "false", link_is_up() ? "true" : "false", rf, page);
    /* La radio : son état, puis celui de son journal. Muette (non reliée, ou d'avant la 0.15.0) : null. */
    bool answers = traces_etat(poste, POSTE);
    n += snprintf(json + n, JSON - (size_t)n, "%s,\"journal\":", answers ? poste : "null");
    jrncat_state_t js;
    if (answers && traces_journal_state(&js) == TRACES_OK)
        snprintf(json + n, JSON - (size_t)n, "{\"premier\":%lu,\"dernier\":%lu,\"rempli\":%lu,\"bloc\":%lu}}",
                 (unsigned long)js.first, (unsigned long)js.last, (unsigned long)js.fill, (unsigned long)js.cap);
    else
        snprintf(json + n, JSON - (size_t)n, "null}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t e = httpd_resp_sendstr(req, json);
    free(json);
    free(poste);
    return e;
}

/* « GET /journal?bloc=<n>&de=<position> » : un morceau du journal du poste, tel que la radio le garde
 * en flash (16 Ko au plus). L'en-tête X-Journal dit où lire la suite : bloc servi, position après ce
 * morceau, longueur du bloc, capacité d'un bloc, plus ancien et plus récent blocs présents. */
static esp_err_t journal_get(httpd_req_t *req)
{
    char query[64] = "", v[16] = "", hdr[80];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    uint32_t seq = 0, off = 0;
    if (httpd_req_get_url_query_str(req, query, sizeof query) == ESP_OK) {
        if (httpd_query_key_value(query, "bloc", v, sizeof v) == ESP_OK)
            seq = (uint32_t)strtoul(v, NULL, 10);
        if (httpd_query_key_value(query, "de", v, sizeof v) == ESP_OK)
            off = (uint32_t)strtoul(v, NULL, 10) & ~1u;
    }
    if (!seq)
        return plain(req, "400 Bad Request", "Quel bloc ?");
    jrncat_state_t js;
    if (!traces_block_cap() && traces_journal_state(&js) == TRACES_ABSENT)
        return plain(req, "503 Service Unavailable", "Le poste n'a pas de journal : sa mémoire externe ne répond pas.");
    /* En mémoire externe de préférence : l'interne est comptée, avec le Bluetooth et le Wi-Fi ensemble */
    uint32_t cap = 16384;
    uint8_t *buf = heap_caps_malloc_prefer(cap, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!buf)
        buf = heap_caps_malloc(cap = 4096, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!buf)
        return plain(req, "503 Service Unavailable", "Mémoire du module insuffisante pour l'instant.");
    jrncat_piece_t p;
    traces_result_t r = traces_piece(seq, off, buf, cap, &p);
    esp_err_t e;
    if (r == TRACES_SILENT) {
        e = plain(req, "503 Service Unavailable", "Le poste ne répond pas pour le journal : il faut la version 0.15.0 de la "
                                                  "radio, et qu'elle soit allumée.");
    } else if (r == TRACES_ABSENT) {
        snprintf(hdr, sizeof hdr, "0 0 0 %lu %lu %lu", (unsigned long)traces_block_cap(), (unsigned long)p.first,
                 (unsigned long)p.last);
        httpd_resp_set_hdr(req, "X-Journal", hdr);
        e = plain(req, "404 Not Found", "Ce bloc du journal n'existe pas, ou plus.");
    } else {
        /* Octets d'une flash effacée (reste d'une coupure de courant au milieu d'une écriture) : retirés */
        uint32_t n = 0;
        for (uint32_t i = 0; i < p.got; i++)
            if (buf[i] < 0xF8 && buf[i])
                buf[n++] = buf[i];
        snprintf(hdr, sizeof hdr, "%lu %lu %lu %lu %lu %lu", (unsigned long)seq, (unsigned long)(off + p.got),
                 (unsigned long)p.len, (unsigned long)traces_block_cap(), (unsigned long)p.first, (unsigned long)p.last);
        httpd_resp_set_hdr(req, "X-Journal", hdr);
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        e = httpd_resp_send(req, (const char *)buf, (ssize_t)n);
    }
    heap_caps_free(buf);
    return e;
}

/* « GET /journal/module » : les traces que le module a encore en mémoire, sans passer par la radio.
 * C'est ce qui reste à lire quand elle ne répond pas. X-Horloge : l'horloge du module, en
 * millisecondes, celle qui date chaque ligne. */
static esp_err_t journal_module_get(httpd_req_t *req)
{
    char buf[1024], hdr[16];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    snprintf(hdr, sizeof hdr, "%lu", (unsigned long)esp_log_timestamp());
    httpd_resp_set_hdr(req, "X-Horloge", hdr);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    uint32_t pos = traces_module_tail(JRNCAT_RING);
    size_t n;
    while ((n = traces_module_read(&pos, buf, sizeof buf)) > 0)
        if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK)
            return ESP_FAIL;
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* « GET /micro.wav » : ce que les micros du module ont entendu à la dernière écoute des bips de
 * synchronisation (micro.h), pour comprendre une mesure manquée. Deux voies : les deux micros. */
static esp_err_t micro_get(httpd_req_t *req)
{
    char buf[1024];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    if (!micro_wav_size())
        return plain(req, "404 Not Found", "Pas d'écoute à donner : le poste n'a pas encore mesuré d'enceinte avec ses micros depuis son allumage, ou une écoute est en cours.");
    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    size_t pos = 0, n;
    while ((n = micro_wav_read(pos, (uint8_t *)buf, sizeof buf)) > 0) {
        if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK)
            return ESP_FAIL;
        pos += n;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* « POST /synchro » : une demande pour le poste et son enceinte (synchro.h), en un mot et ses
 * nombres ; rend l'état qui en résulte. */
static esp_err_t synchro_post(httpd_req_t *req)
{
    char body[160] = "", msg[40], json[160];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    if (req->content_len >= sizeof body || !recv_full(req, (uint8_t *)body, req->content_len))
        return plain(req, "400 Bad Request", "Demande incomprise.");
    if (synchro_note(body))
        return plain(req, "200 OK", "Noté.");
    if (!synchro_demand(body, msg, sizeof msg))
        return plain(req, "400 Bad Request", "Demande incomprise.");
    const char *err = synchro_ask(msg, json, sizeof json);
    if (err)
        return plain(req, "409 Conflict", err);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

/* ---------------------------------------------------------------- télécommande */

/* « GET /tel » : ce que montre le poste (tele.h) ; « GET /tel?l=1 » : avec ses présélections et ses
 * stations. La réponse vient de ce que la radio a déjà dit : la lire ne lui demande rien, sinon, toutes
 * les deux secondes, un mot pour dire que la page regarde encore. */
static esp_err_t tel_get(httpd_req_t *req)
{
    char q[8] = "", msg[24];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!link_is_up())
        return httpd_resp_sendstr(req, "{\"etat\":false,\"lien\":false}");
    bool list = httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && !strcmp(q, "l=1");
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    for (int i = 0; i < 3 && tele_due(now, list, msg, sizeof msg); i++)
        link_event("%s", msg);
    /* le temps de la réponse seulement ; avec la liste, hors de la mémoire interne (memoire.h) */
    size_t cap = list ? TELE_JSON_MAX : 700;
    char *json = malloc(cap);
    size_t n = json ? tele_json(json, cap, now, list) : 0;
    esp_err_t e = n ? httpd_resp_send(req, json, (ssize_t)n) : plain(req, "503 Service Unavailable", "Mémoire du module insuffisante pour l'instant.");
    free(json);
    return e;
}

/* « POST /tel » : un ordre pour le poste, en un mot et son nombre (tele.h). Il part sans attendre : la
 * radio dit d'elle-même ce qui a changé, et la page le lit à sa lecture suivante. */
static esp_err_t tel_post(httpd_req_t *req)
{
    char body[24] = "", msg[24];
    web_used();
    if (!from_our_page(req))
        return plain(req, "403 Forbidden", NOT_OURS);
    if (req->content_len >= sizeof body || !recv_full(req, (uint8_t *)body, req->content_len) || !tele_order(body, msg, sizeof msg))
        return plain(req, "400 Bad Request", "Ordre incompris.");
    if (!link_is_up())
        return plain(req, "409 Conflict", "La radio n'est pas reliée au module.");
    link_event("%s", msg);
    return plain(req, "200 OK", "");
}

static bool server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 18;
    https_prepare(&cfg);
    if (!sons_sem)
        sons_sem = xSemaphoreCreateBinary();
    /* la liste des stations de la télécommande : hors de la mémoire interne, ou pas de liste */
    static void *tele_mem;
    static bool tele_ready;
    if (!tele_ready) {
        tele_mem = heap_caps_malloc(TELE_MEMORY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        tele_init(tele_mem, tele_mem ? TELE_MEMORY : 0);
        tele_ready = true;
    }
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "serveur web : démarrage impossible");
        server = NULL;
        return false;
    }
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_get},
        {.uri = "/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/esp32", .method = HTTP_POST, .handler = esp32_post},
        {.uri = "/radio", .method = HTTP_POST, .handler = radio_post},
        {.uri = "/rpkey", .method = HTTP_POST, .handler = rpkey_post},
        {.uri = "/ghjeton", .method = HTTP_POST, .handler = ghjeton_post},
        {.uri = "/sons", .method = HTTP_GET, .handler = sons_get},
        {.uri = "/son", .method = HTTP_POST, .handler = son_post},
        {.uri = "/son/suppr", .method = HTTP_POST, .handler = son_del_post},
        {.uri = "/etat", .method = HTTP_GET, .handler = etat_get},
        {.uri = "/journal", .method = HTTP_GET, .handler = journal_get},
        {.uri = "/journal/module", .method = HTTP_GET, .handler = journal_module_get},
        {.uri = "/synchro", .method = HTTP_POST, .handler = synchro_post},
        {.uri = "/micro.wav", .method = HTTP_GET, .handler = micro_get},
        {.uri = "/tel", .method = HTTP_GET, .handler = tel_get},
        {.uri = "/tel", .method = HTTP_POST, .handler = tel_post},
    };
    for (unsigned i = 0; i < sizeof uris / sizeof uris[0]; i++)
        if (httpd_register_uri_handler(server, &uris[i]) != ESP_OK) {
            httpd_stop(server);
            server = NULL;
            return false;
        }
    memoire_note(MEMOIRE_PAGE);
    return true;
}

bool update_web_start(void)
{
    return server || server_start();
}

bool update_web_on(void)
{
    return server != NULL;
}

/* ---------------------------------------------------------------- mode mise à jour */

/* Dit à la radio où en est le mode. « UPDATE V2 » : ce modem n'ouvre pas de point d'accès, la page
 * est sur le réseau de la maison, réglé à l'écran de la radio. Les radios d'avant la version 0.8.0
 * ne connaissent pas ce message ; elles reçoivent l'adresse sous la forme qu'elles attendent
 * (net_announce_old). */
static void announce(void)
{
    link_event("UPDATE V2");
    if (net_ip()[0]) {
        link_event("UPDATE STA %s", net_ip());
        net_announce_old();
    } else if (!net_has_creds()) {
        link_event("UPDATE NOWIFI");
    }
    if (trial)
        link_event("UPDATE TRIAL %s", esp_app_get_description()->version);
}

static void update_start(const char *k)
{
    if (strlen(k) < 8 || strlen(k) >= sizeof key) {
        link_event("ERR UPDATE cle de 8 a 23 caracteres");
        return;
    }
    if (on) {
        /* Déjà lancé. La radio garde sa clé tant que son mode est lancé ; une autre vient d'un
         * redémarrage de la radio, qui a tiré une nouvelle clé : c'est elle qui vaut désormais. */
        snprintf(key, sizeof key, "%s", k);
        announce();
        return;
    }
    snprintf(key, sizeof key, "%s", k);
    /* En mode mise à jour, le Wi-Fi tourne sans le Bluetooth : toute la radio et toute la mémoire
     * vont au transfert. (En replay, les deux tournent ensemble : net.c.) Bluetooth lancé, même s'il
     * n'est pas encore prêt : on redémarre, et update_boot() reprend ici sur un modem neuf.
     * « UPDATE OFF » redémarre de même vers le Bluetooth. Une version à l'essai, elle, n'a jamais
     * lancé le Bluetooth : elle ne redémarre pas, ce serait revenir à l'ancienne. */
    if (bt_started()) {
        ESP_LOGI(TAG, "redémarrage vers le mode mise à jour");
        boot_magic = BOOT_MAGIC;
        memcpy(boot_key, key, sizeof boot_key);
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }

    /* Client du réseau de la maison, celui du replay : le modem n'ouvre pas de réseau à lui */
    if (!net_update_start()) {
        mode_failed = true;
        key[0] = 0;
        link_event("ERR UPDATE wifi");
        return;
    }
    if (!update_web_start()) {
        mode_failed = true;
        key[0] = 0;
        link_event("ERR UPDATE serveur web");
        return;
    }
    on = true;
    ESP_LOGI(TAG, "mode mise à jour : la page s'ouvre à l'adresse du modem sur le réseau de la maison");
    announce();
    if (boot_no_rollback)
        link_event("UPDATE WARN chargeur sans retour");
}

bool update_command(const char *cmd)
{
    if (!strncmp(cmd, "UPDATE ON ", 10)) {
        update_start(cmd + 10);
    } else if (!strcmp(cmd, "UPDATE OFF")) {
        /* La radio l'envoie aussi à chaque établissement de la liaison quand elle n'est pas en
         * mode mise à jour : si elle a redémarré, le modem ne reste pas en Wi-Fi. */
        if (trial) {
            trial_off = true;      /* l'essai en décide : sans preuve, l'ancienne version revient */
        } else if (on) {
            link_event("UPDATE OFF");
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
    } else if (!strcmp(cmd, "UPDATE REVERT")) {
        /* Retour à la version du modem gardée dans l'autre zone, si son image est entière. Elle
             * redémarre à l'essai, comme une version neuve, et doit faire les mêmes preuves. */
        const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
        if (trial || uploaded) {
            link_event("ERR UPDATE version a l'essai");
        } else if (!on) {
            link_event("ERR UPDATE hors mode mise a jour");
        } else if (!other || esp_ota_set_boot_partition(other) != ESP_OK) {
            link_event("ERR UPDATE pas d'autre version");
        } else {
            uploaded = true;
            link_event("UPDATE REVERT OK");
            vTaskDelay(pdMS_TO_TICKS(800));
            esp_restart();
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

/* ---------------------------------------------------------------- version à l'essai */

/* Remet l'ancienne version et redémarre dessus */
static void refuse(const char *why)
{
    ESP_LOGE(TAG, "version refusée : %s. Retour à la précédente", why);
    refused_magic = REFUSED_MAGIC;
    esp_ota_mark_app_invalid_rollback_and_reboot();
    /* Encore là : aucune autre version à remettre. Celle-ci est la seule ; la garder vaut mieux
     * qu'un modem sans rien à démarrer. */
    ESP_LOGE(TAG, "aucune version précédente utilisable : celle-ci est gardée");
    refused_magic = 0;
    esp_ota_mark_app_valid_cancel_rollback();
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

/* Filet : si l'essai lui-même se bloque, la version ne reste pas indéfiniment en attente */
static void trial_deadline(void *arg)
{
    if (trial)
        refuse("essai sans issue après 25 minutes");
}

#define PROOF_PERIOD_S 30u

void update_proved(void)
{
    trial_client = true;
}

static void trial_task(void *arg)
{
    trial_t t;
    trial_begin(&t, (uint32_t)(esp_timer_get_time() / 1000000));
    uint32_t next_proof = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        /* Sans attendre que quelqu'un rouvre la page : la version essaie elle-même de retrouver
         * GitHub, et réessaie tant qu'elle n'y est pas arrivée */
        uint32_t s = (uint32_t)(esp_timer_get_time() / 1000000);
        if (on && net_ip()[0] && s >= next_proof) {
            next_proof = s + PROOF_PERIOD_S;
            majnet_prove();
        }
        trial_input_t in = {
            .link_up = link_is_up(),
            .mode_on = on,
            .mode_failed = mode_failed,
            .off_asked = trial_off,
            .client_ok = trial_client,
        };
        trial_verdict_t v = trial_step(&t, (uint32_t)(esp_timer_get_time() / 1000000), &in);
        if (v == TRIAL_REFUSE)
            refuse(t.why);
        if (v == TRIAL_CONFIRM)
            break;
    }
    esp_ota_mark_app_valid_cancel_rollback();
    trial = false;
    ESP_LOGI(TAG, "nouvelle version confirmée : elle saura recevoir la suivante");
    link_event("UPDATE MODEM OK %s", esp_app_get_description()->version);
    /* La radio a pu arrêter son mode au même instant : revenir au Bluetooth */
    if (trial_off) {
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
    vTaskDelete(NULL);
}

bool update_trial_boot(void)
{
    if (refused_magic == REFUSED_MAGIC)
        link_event("UPDATE MODEM REFUSED");    /* partira quand la liaison sera établie */
    refused_magic = 0;
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK)
        return false;
    /* « NEW » vu ici : le chargeur flashé n'a pas le retour arrière (il aurait écrit « à vérifier »).
     * L'essai se déroule quand même, mais une version qui plante au démarrage ne serait pas remplacée. */
    boot_no_rollback = state == ESP_OTA_IMG_NEW;
    if (state != ESP_OTA_IMG_PENDING_VERIFY && state != ESP_OTA_IMG_NEW)
        return false;
    trial = true;
    ESP_LOGW(TAG, "version %s à l'essai : elle sera gardée si elle retrouve GitHub, ou si la page se rouvre avec la clé%s",
             esp_app_get_description()->version, boot_no_rollback ? " (chargeur sans retour arrière !)" : "");
    esp_timer_handle_t timer;
    const esp_timer_create_args_t a = {.callback = trial_deadline, .name = "essai"};
    if (esp_timer_create(&a, &timer) == ESP_OK)
        esp_timer_start_once(timer, 25ull * 60 * 1000000);
    xTaskCreate(trial_task, "essai", 4096, NULL, 3, NULL);
    return true;
}
