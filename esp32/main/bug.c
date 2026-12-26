#include "bug.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"
#include "btlink_proto.h"
#include "bugcat.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "majnet.h"
#include "net.h"
#include "nvs.h"
#include "replay.h"
#include "traces.h"

static const char *TAG = "bug";

/* (Redéfini par tests/pageqemu, qui joue GitHub sur le Mac.) */
#ifndef BUG_API
#define BUG_API "https://api.github.com/repos/" BUG_DEPOT
#endif
#define HTTP_MS 20000
#define TOKEN_MAX 255
#define NVS_SPACE "wifi"            /* celui du réseau et de la clé Radio France */
#define NVS_TOKEN "ghjeton"
#define NVS_LAST "ghticket"

/* ---------------------------------------------------------------- jeton */

typedef enum { TOK_UNCHECKED, TOK_CHECKING, TOK_OK, TOK_REFUSED, TOK_NO_RIGHT, TOK_NO_ANSWER } tok_state_t;
static volatile tok_state_t tok_state;
static volatile uint32_t tok_gen;   /* change à chaque jeton : une réponse au sujet de l'ancien est ignorée */
static int8_t tok_have = -1;        /* -1 : pas encore lu */
static uint32_t last_number;
static bool last_read;

/* Le jeton ne reste pas en mémoire vive : il est relu quand on s'en sert */
static bool token_read(char *out, size_t size)
{
    nvs_handle_t h;
    size_t n = size;
    out[0] = 0;
    if (nvs_open(NVS_SPACE, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, NVS_TOKEN, out, &n) != ESP_OK)
            out[0] = 0;
        nvs_close(h);
    }
    tok_have = out[0] != 0;
    return out[0] != 0;
}

bool bug_token_present(void)
{
    if (tok_have < 0) {
        char *t = malloc(TOKEN_MAX + 1);
        if (!t)
            return false;
        token_read(t, TOKEN_MAX + 1);
        memset(t, 0, TOKEN_MAX + 1);
        free(t);
    }
    return tok_have > 0;
}

bool bug_token_set(const char *token)
{
    nvs_handle_t h;
    if (strlen(token) > TOKEN_MAX || nvs_open(NVS_SPACE, NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_set_str(h, NVS_TOKEN, token) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) {
        tok_have = token[0] != 0;
        tok_gen++;
        tok_state = TOK_UNCHECKED;
    }
    return ok;
}

const char *bug_token_text(void)
{
    if (!bug_token_present())
        return "absent";
    switch (tok_state) {
    case TOK_CHECKING: return "enregistré, vérification en cours";
    case TOK_OK: return "enregistré, accepté par GitHub";
    case TOK_REFUSED: return "enregistré, mais refusé par GitHub";
    case TOK_NO_RIGHT: return "enregistré, mais sans le droit de créer un ticket";
    case TOK_NO_ANSWER: return "enregistré, non vérifié (GitHub injoignable)";
    default: return "enregistré";
    }
}

uint32_t bug_last_number(void)
{
    if (!last_read) {
        nvs_handle_t h;
        last_read = true;
        if (nvs_open(NVS_SPACE, NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_u32(h, NVS_LAST, &last_number) != ESP_OK)
                last_number = 0;
            nvs_close(h);
        }
    }
    return last_number;
}

static void last_save(uint32_t number)
{
    nvs_handle_t h;
    last_number = number;
    last_read = true;
    if (nvs_open(NVS_SPACE, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_u32(h, NVS_LAST, number) == ESP_OK)
            nvs_commit(h);
        nvs_close(h);
    }
}

/* ---------------------------------------------------------------- GitHub */

/* Un bloc hors de la mémoire interne, comptée (memoire.h), tant que l'externe en a */
static void *ext_alloc(size_t n)
{
    return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

/* Envoie `len` octets de JSON à `url`, avec le jeton. Retourne le statut HTTP, 0 s'il n'y a pas eu de
 * réponse ; le début de la réponse est dans `resp`. */
static int post(const char *token, const char *url, const char *body, size_t len, char *resp, size_t size)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "radio-reveil",
        .timeout_ms = HTTP_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,          /* l'en-tête du jeton fait jusqu'à 280 caractères */
    };
    int status = 0;
    resp[0] = 0;
    size_t auth_size = strlen(token) + 8;
    char *auth = malloc(auth_size);
    if (!auth)
        return 0;
    snprintf(auth, auth_size, "Bearer %s", token);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
        esp_http_client_set_header(c, "Authorization", auth);
        esp_http_client_set_header(c, "Accept", "application/vnd.github+json");
        esp_http_client_set_header(c, "X-GitHub-Api-Version", "2022-11-28");
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_err_t e = esp_http_client_open(c, (int)len);
        bool ok = e == ESP_OK;
        for (size_t at = 0; ok && at < len;) {
            int n = esp_http_client_write(c, body + at, (int)(len - at < 2048 ? len - at : 2048));
            ok = n > 0;
            if (ok)
                at += (size_t)n;
        }
        if (ok && esp_http_client_fetch_headers(c) >= 0) {
            status = esp_http_client_get_status_code(c);
            size_t got = 0;
            while (got + 1 < size) {
                int n = esp_http_client_read(c, resp + got, (int)(size - 1 - got));
                if (n <= 0)
                    break;
                got += (size_t)n;
            }
            resp[got] = 0;
        } else {
            ESP_LOGW(TAG, "GitHub ne répond pas (%s)", esp_err_to_name(e));
        }
        esp_http_client_cleanup(c);
    } else {
        ESP_LOGW(TAG, "pas de mémoire pour joindre GitHub");
    }
    memset(auth, 0, auth_size);          /* le jeton ne reste pas dans un bloc rendu */
    free(auth);
    return status;
}

static const char *net_ready(void)
{
    if (net_updating())
        return net_ip()[0] ? NULL : "WIFI";
    net_result_t r = net_up(25000);
    return r == NET_OK ? NULL : r == NET_NO_CREDS ? "NOWIFI" : "WIFI";
}

/* ---------------------------------------------------------------- vérification du jeton */

/* Un ticket sans titre : GitHub contrôle d'abord le droit d'en créer, puis refuse celui-ci faute de
 * titre (422). Rien n'est créé, et l'on sait si le jeton servira le jour où il le faudra. */
static void check_job(void *arg)
{
    uint32_t gen = (uint32_t)(uintptr_t)arg;
    char *token = malloc(TOKEN_MAX + 1), *resp = malloc(512);
    int status = 0;
    if (token && resp && token_read(token, TOKEN_MAX + 1) && !net_ready())
        status = post(token, BUG_API "/issues", "{}", 2, resp, 512);
    if (token)
        memset(token, 0, TOKEN_MAX + 1);
    free(token);
    free(resp);
    if (!net_updating())
        replay_net_used();
    ESP_LOGI(TAG, "jeton GitHub : statut %d", status);
    if (gen == tok_gen && tok_state == TOK_CHECKING)    /* sinon il a encore changé entre-temps */
        tok_state = status == 422 ? TOK_OK : status == 401 ? TOK_REFUSED
                    : status == 403 || status == 404 ? TOK_NO_RIGHT : TOK_NO_ANSWER;
}

void bug_token_check(void)
{
    if (!bug_token_present() || tok_state == TOK_CHECKING)
        return;
    tok_state = TOK_CHECKING;
    if (!majnet_run(check_job, (void *)(uintptr_t)tok_gen))
        tok_state = TOK_UNCHECKED;      /* une mise à jour ou un ticket est en route : il le dira */
}

/* ---------------------------------------------------------------- ticket */

/* Tout ce qu'il faut le temps d'un envoi, hors de la pile et de la mémoire interne */
typedef struct {
    char token[TOKEN_MAX + 1];
    char etat[1600];                /* état du poste rendu par la radio */
    char resp[2048];                /* début de la réponse de GitHub */
    char module[400], note[320], url[160], cause[24];
    char ssid[33], phone[64], speaker[64];
    jrncat_state_t js;
    bugcat_doc_t doc;
    bugcat_log_t log;
} work_t;

typedef struct {
    char title[BUGCAT_TITLE_MAX + 1];
} job_t;

static volatile bool reporting;
static char reporting_title[BUGCAT_TITLE_MAX + 1];
/* Dernier ticket créé depuis l'allumage du module : le même titre redemandé peu après est le même
 * bug, dont la radio n'a pas reçu l'issue (« BUG DONE » perdu, délai dépassé). Elle reçoit le numéro
 * déjà donné, pas un second ticket. */
#define SAME_BUG_MS 300000
static char done_title[BUGCAT_TITLE_MAX + 1];
static uint32_t done_number;
static int done_sent;
static int64_t done_at;

bool bug_busy(void)
{
    return reporting;
}

/* Morceau du journal, demandé à la radio par la liaison (traces.c) */
static bugcat_rd_t journal_read(void *ctx, uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, uint32_t *got)
{
    for (int tries = 0; tries < 3; tries++) {
        jrncat_piece_t p;
        traces_result_t r = traces_piece(seq, off, buf, cap, &p);
        if (r == TRACES_OK) {
            *got = p.got;
            return BUGCAT_RD_OK;
        }
        if (r == TRACES_ABSENT)
            return BUGCAT_RD_ABSENT;
        vTaskDelay(pdMS_TO_TICKS(200));     /* la liaison avait autre chose à porter : on redemande */
    }
    return BUGCAT_RD_SILENT;
}

/* L'état du poste et celui de son journal se demandent une fois chacun, au moment où le Wi-Fi vient de
 * démarrer : la liaison avec la radio saute alors un instant (0,2 s relevé sur le poste), et la
 * question ou sa réponse peut s'y perdre. Sans nouvel essai, le ticket partirait sans journal. */
static bool etat_read(char *json, size_t size)
{
    for (int tries = 0; tries < 3; tries++) {
        if (tries)
            vTaskDelay(pdMS_TO_TICKS(500));
        if (traces_etat(json, size))
            return true;
    }
    return false;
}

static traces_result_t state_read(jrncat_state_t *s)
{
    traces_result_t r = TRACES_SILENT;
    for (int tries = 0; tries < 3 && r == TRACES_SILENT; tries++) {
        if (tries)
            vTaskDelay(pdMS_TO_TICKS(500));
        r = traces_journal_state(s);
    }
    return r;
}

static void module_lines(char *buf, size_t size)
{
    wifi_ap_record_t ap = {0};
    bool joined = net_ip()[0] && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    int n = snprintf(buf, size,
                     "- Version : %s\n- En marche depuis (s) : %lu\n- Dernier démarrage : %s\n"
                     "- Mémoire libre (octets) : interne %u, au plus bas %u, externe %u\n- Bluetooth : %s\n",
                     esp_app_get_description()->version, (unsigned long)(esp_timer_get_time() / 1000000), traces_reset_text(),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), bt_is_on() ? "allumé" : "éteint");
    if (joined && n > 0 && (size_t)n < size)
        snprintf(buf + n, size - (size_t)n, "- Wi-Fi : %d dBm, canal %d\n", ap.rssi, ap.primary);
}

static const char *status_error(work_t *w, int status)
{
    if (status == 201)
        return NULL;
    if (status)
        ESP_LOGW(TAG, "GitHub a répondu %d : %.160s", status, w->resp);
    if (!status)
        return "NET";
    if (status == 401)
        return "REFUS";
    /* 403 est aussi la réponse à trop de demandes : ce n'est alors pas le jeton qui est en cause */
    if (status == 404 || (status == 403 && !strstr(w->resp, "rate limit")))
        return "DROIT";
    snprintf(w->cause, sizeof w->cause, "GITHUB %d", status);
    return w->cause;
}

/* Les lignes du journal pour le message `k`, entre le début du message et sa fin */
static void journal_part(work_t *w, uint32_t total, uint32_t part0, uint32_t partn, int k, uint8_t *piece, uint32_t piece_cap)
{
    uint32_t a, b;
    replay_net_used();              /* le Wi-Fi sert : il n'est pas coupé comme un Wi-Fi resté sans usage */
    bugcat_log_begin(&w->log, &w->doc, BUGCAT_BODY_MAX - BUGCAT_END_KEEP, BUGCAT_END_KEEP, false);
    bugcat_log_mask(&w->log, w->ssid, "(réseau)");
    bugcat_log_mask(&w->log, w->phone, "(téléphone)");
    bugcat_log_mask(&w->log, w->speaker, "(enceinte)");
    if (total && bugcat_part(total, part0, partn, k, &a, &b)) {
        if (!bugcat_log_range(&w->log, &w->js, a, b, journal_read, NULL, piece, piece_cap))
            ESP_LOGW(TAG, "la radio a cessé de rendre son journal : le message %d part avec ce qui a été lu", k);
    } else if (!k) {
        /* Pas de journal du poste : les traces que le module a encore en mémoire */
        uint32_t pos = traces_module_tail(part0 < JRNCAT_RING ? part0 : JRNCAT_RING);
        size_t n;
        while ((n = traces_module_read(&pos, (char *)piece, piece_cap < 1024 ? piece_cap : 1024)) > 0)
            bugcat_log_feed(&w->log, piece, n);
    }
    bugcat_log_end(&w->log);
}

/* Retourne NULL si le ticket est créé (`*number`, et `*sent` messages), sinon la cause */
static const char *report(work_t *w, const char *title, uint32_t *number, int *sent)
{
    if (!token_read(w->token, sizeof w->token))
        return "JETON";
    link_event("BUG P WIFI");
    const char *err = net_ready();
    if (err)
        return err;
    link_event("BUG P JOURNAL");
    /* Sans mémoire externe, un seul message, court : la mémoire interne ne porte pas 72 Ko */
    size_t cap = BUGCAT_DOC_CAP;
    uint32_t part0 = BUGCAT_PART0, partn = BUGCAT_PARTN, piece_cap = 16384;
    char *doc = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool small = !doc;
    if (small) {
        cap = BUGCAT_SMALL_CAP;
        part0 = partn = BUGCAT_SMALL_PART;
        doc = malloc(cap);
    }
    uint8_t *piece = small ? NULL : ext_alloc(piece_cap);
    if (!piece)
        piece = malloc(piece_cap = 4096);
    if (!doc || !piece) {
        free(doc);
        free(piece);
        return "MEM";
    }

    bool has_etat = etat_read(w->etat, sizeof w->etat);
    traces_result_t jr = state_read(&w->js);
    uint32_t total = jr == TRACES_OK ? bugcat_total(&w->js) : 0;
    int parts = small || !total ? 1 : bugcat_parts(total, part0, partn);
    snprintf(w->ssid, sizeof w->ssid, "%s", net_ssid());
    if (has_etat) {
        bugcat_etat_value(w->etat, "telephone", w->phone, sizeof w->phone);
        bugcat_etat_value(w->etat, "enceinte", w->speaker, sizeof w->speaker);
        if (!strcmp(w->phone, "aucun"))
            w->phone[0] = 0;
        if (!strcmp(w->speaker, "aucune"))
            w->speaker[0] = 0;
    }
    module_lines(w->module, sizeof w->module);
    if (!total)
        snprintf(w->note, sizeof w->note, "Le poste n'a pas rendu son journal (%s) : voici les traces que le module a "
                                          "encore en mémoire, les plus récentes en bas.",
                 jr == TRACES_ABSENT ? "sa mémoire externe ne répond pas" : jr == TRACES_OK ? "il est vide" : "la radio ne répond pas");
    else if (parts > 1)
        snprintf(w->note, sizeof w->note, "Les dernières lignes du journal du poste, les plus récentes en bas. Celles "
                                          "d'avant sont dans les commentaires (%d).", parts - 1);
    else
        snprintf(w->note, sizeof w->note, "Les dernières lignes du journal du poste, les plus récentes en bas.%s",
                 small ? " Le module manquait de mémoire : il n'y en a que 8 Ko." : "");

    bugcat_doc_begin(&w->doc, doc, cap);
    bugcat_issue_begin(&w->doc, title, has_etat ? w->etat : NULL, w->module, w->note);
    journal_part(w, total, part0, partn, 0, piece, piece_cap);
    if (!bugcat_doc_end(&w->doc, &w->log)) {
        err = "MEM";
    } else {
        ESP_LOGI(TAG, "ticket : %u octets, %lu lignes du journal%s", (unsigned)w->doc.len, (unsigned long)w->log.lines,
                 parts > 1 ? ", la suite en commentaires" : "");
        link_event("BUG P ENVOI");
        replay_net_used();
        err = status_error(w, post(w->token, BUG_API "/issues", doc, w->doc.len, w->resp, sizeof w->resp));
    }
    if (!err) {
        /* « "number":12 » : le premier de la réponse est celui du ticket. Introuvable, le ticket existe
         * quand même (201) : il est annoncé sans numéro, plutôt que refait par un nouvel essai. */
        const char *p = strstr(w->resp, "\"number\":");
        *number = p ? (uint32_t)strtoul(p + 9, NULL, 10) : 0;
        *sent = 1;
        tok_state = TOK_OK;
        if (*number)
            last_save(*number);
        else
            ESP_LOGW(TAG, "ticket créé, mais son numéro n'est pas dans la réponse de GitHub");
        snprintf(w->url, sizeof w->url, BUG_API "/issues/%" PRIu32 "/comments", *number);
        /* La suite du journal : un commentaire qui ne passe pas n'empêche pas le ticket d'exister */
        for (int k = 1; k < parts && *number; k++) {
            link_event("BUG P SUITE %d %d", k, parts - 1);
            bugcat_doc_begin(&w->doc, doc, cap);
            bugcat_comment_begin(&w->doc, k, parts - 1);
            journal_part(w, total, part0, partn, k, piece, piece_cap);
            if (!bugcat_doc_end(&w->doc, &w->log) || !w->log.lines)
                break;
            int status = post(w->token, w->url, doc, w->doc.len, w->resp, sizeof w->resp);
            if (status != 201) {
                ESP_LOGW(TAG, "suite %d du journal non envoyée (statut %d)", k, status);
                break;
            }
            (*sent)++;
        }
    } else if (!strcmp(err, "REFUS")) {
        tok_state = TOK_REFUSED;
    } else if (!strcmp(err, "DROIT")) {
        tok_state = TOK_NO_RIGHT;
    }
    free(doc);
    free(piece);
    return err;
}

static void report_job(void *arg)
{
    job_t *j = arg;
    uint32_t number = 0;
    int sent = 0;
    work_t *w = ext_alloc(sizeof *w);
    char cause[sizeof w->cause] = "MEM";
    const char *err = cause;
    if (w) {
        memset(w, 0, sizeof *w);
        err = report(w, j->title, &number, &sent);
        if (err)
            snprintf(cause, sizeof cause, "%s", err);
        memset(w->token, 0, sizeof w->token);
        free(w);
    }
    if (!net_updating())
        replay_net_used();              /* le Wi-Fi s'éteindra comme après une écoute */
    /* Le CRC du titre accompagne l'issue : la radio y reconnaît sa déclaration, et pas une autre */
    unsigned crc = bl_crc16((const uint8_t *)j->title, strlen(j->title));
    if (!err) {
        memcpy(done_title, j->title, sizeof done_title);
        done_number = number;
        done_sent = sent;
        done_at = esp_timer_get_time();
    }
    free(j);
    reporting = false;
    if (err) {
        ESP_LOGW(TAG, "ticket non créé : %s", cause);
        link_event("BUG ERR %s", cause);
    } else {
        ESP_LOGI(TAG, "ticket n° %" PRIu32 " créé sur GitHub, %d message(s)", number, sent);
        link_event("BUG DONE %" PRIu32 " %d %04x", number, sent, crc);
    }
}

bool bug_command(const char *cmd)
{
    static bugcat_title_t title;
    const char *why;
    switch (bugcat_command(&title, cmd, &why)) {
    case BUGCAT_NOT_MINE:
        return false;
    case BUGCAT_MORE:
        break;
    case BUGCAT_BAD:
        link_event("BUG ERR %s", why);
        break;
    case BUGCAT_GO:
        /* Le même titre une seconde fois : la radio n'a pas reçu « BUG OK », et le travail est en
         * route. Un autre titre pendant ce temps attendra. */
        if (reporting) {
            link_event(strcmp(title.title, reporting_title) ? "BUG ERR BUSY" : "BUG OK");
            break;
        }
        /* Le même titre que le ticket créé il y a un instant : c'est lui, voir SAME_BUG_MS */
        if (done_at && !strcmp(title.title, done_title) && esp_timer_get_time() - done_at < SAME_BUG_MS * 1000LL) {
            ESP_LOGI(TAG, "même titre que le ticket n° %" PRIu32 ", créé à l'instant : pas de second ticket", done_number);
            link_event("BUG OK");
            link_event("BUG DONE %" PRIu32 " %d %04x", done_number, done_sent,
                       (unsigned)bl_crc16((const uint8_t *)done_title, strlen(done_title)));
            break;
        }
        job_t *j = calloc(1, sizeof *j);
        if (!j) {
            link_event("BUG ERR MEM");
            break;
        }
        memcpy(j->title, title.title, sizeof j->title);
        memcpy(reporting_title, title.title, sizeof reporting_title);
        if (!net_updating())
            replay_net_watch();         /* c'est le replay qui éteint le Wi-Fi resté sans usage */
        reporting = true;
        link_event("BUG OK");           /* avant le travail, dont le premier message suit aussitôt */
        if (!majnet_run(report_job, j)) {
            reporting = false;
            free(j);
            link_event("BUG ERR BUSY");     /* une recherche de mise à jour est en cours */
        }
        break;
    }
    return true;
}
