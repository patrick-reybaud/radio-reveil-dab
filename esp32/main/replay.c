#include "replay.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "chan.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "m4a.h"
#include "net.h"
#include "nvs.h"
#include "rpapi.h"
#include "update.h"
#include "wradio.h"

static const char *TAG = "replay";

#define API_URL "https://openapi.radiofrance.fr/v1/graphql"
#define API_TIMEOUT_MS 45000     /* une tranche de grille demande de 3 à 30 s à l'API */
#define API_MAX (256 * 1024)     /* réponse la plus longue acceptée */
#define AUDIO_RING 65536u        /* 4 s à 128 kbit/s ; la radio garde l'avance, bien plus longue */
#define LIST_RING 16384u
#define WIFI_IDLE_MS 120000      /* Wi-Fi coupé après ce temps sans demande ni écoute */
#define URL_MAX 320
#define STORE 1024               /* émissions dont on garde l'adresse : une dizaine de journées */
#define REPLAY_TITLE 160         /* titre d'une ligne de liste */
#define SHOW_URL 160             /* adresse de la page d'une émission, zéro final compris */
#define PAGE_MAX (512u * 1024u)  /* page d'une diffusion : l'adresse de son fichier est dans les premiers kilo-octets */
#define SITE_MAX (128u * 1024u)  /* une page de la liste d'épisodes du site : 35 à 60 Ko */
#define SITE_MS 15000            /* temps laissé au site pour la donner */
#define JOB_MS 70000             /* la radio renonce au bout de 80 s (rpcat.c) : répondre avant */
#define MOOV_MAX (2048u * 1024u) /* table d'un fichier M4A : trois heures d'émission */

/* Adresses des émissions annoncées à la radio, qui ne connaît que leur numéro. `url` est le fichier
 * MP3 donné par l'API, ou (`page`) la page de la diffusion, où l'adresse de son fichier reste à lire. */
typedef struct {
    uint32_t id, duration;
    bool page;
    char url[URL_MAX], show_url[SHOW_URL];
} entry_t;
static entry_t *store;
static uint32_t next_id;
static SemaphoreHandle_t store_lock;

typedef struct {
    bool show;                   /* épisodes d'une émission, sinon tranche de grille */
    bool find;                   /* recherche d'émissions par mots */
    bool by_url;                 /* épisodes : l'émission est désignée par `url`, non par `id` */
    char station[32];
    int64_t start, end;
    uint32_t id;
    char cursor[24];
    char url[SHOW_URL];
    uint8_t gen;
    /* Radios en ligne (wradio.h) : stations de l'annuaire dont le nom contient les mots rangés dans
     * `url`, ou (`top`) les plus écoutées du pays rangé dans `station` */
    bool web, top;
} job_t;

typedef struct {
    uint32_t id, sec;
    uint8_t gen;
    bool live;                   /* radio en ligne : le flux sans fin de l'adresse `url` */
    char url[WRADIO_URL_MAX];
} play_t;

static QueueHandle_t job_q, play_q;      /* une place : la dernière demande remplace la précédente */
static volatile uint8_t list_gen, play_gen;   /* flux voulus par la radio, 0 = aucun */
static volatile bool listing, playing;
static volatile TickType_t last_use;
static volatile TickType_t hold_until;   /* page de configuration : Wi-Fi gardé jusque-là, 0 sinon */
static char api_key[64];
static uint32_t api_calls;
/* Clé collée dans la page web : ce qu'en dit Radio France */
enum { KEY_UNCHECKED, KEY_CHECKING, KEY_ACCEPTED, KEY_REFUSED, KEY_NO_ANSWER };
static volatile uint8_t key_state;
static char find_query[48];              /* mots à chercher (« RP FQ »), pour le « RP FIND » qui suit */
/* Adresse d'une émission favorite, reçue par morceaux (« RP U= » puis « RP U+ ») pour le
 * « RP SHOWU » qui suit : la radio la garde, le modem ne retient rien d'une veille à l'autre */
static char show_url_in[SHOW_URL];
static volatile bool key_changed;        /* la connexion ouverte porte encore l'ancienne clé */
static bool started;
/* La radio sait lire l'AAC (« RP CAP 1 », radio 0.11.0 ou plus) : les diffusions dont l'API ne donne
 * que la page lui sont proposées aussi. Une radio plus ancienne ne dit rien, et n'en reçoit aucune. */
static volatile bool cap_pages;

static void *ext_malloc(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

/* ---------------------------------------------------------------- clé de l'API */

static bool key_load(void)
{
    nvs_handle_t h;
    size_t n = sizeof api_key;
    if (api_key[0])
        return true;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK)
        return false;
    if (nvs_get_str(h, "rfkey", api_key, &n) != ESP_OK)
        api_key[0] = 0;
    nvs_close(h);
    return api_key[0] != 0;
}

static bool key_save(const char *k)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) != ESP_OK)
        return false;
    bool ok = nvs_set_str(h, "rfkey", k) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    strlcpy(api_key, ok ? k : "", sizeof api_key);
    key_changed = true;
    key_state = KEY_UNCHECKED;
    return ok;
}

/* ---------------------------------------------------------------- listes */

static const char *net_error(net_result_t r)
{
    return r == NET_NO_CREDS ? "NOWIFI" : "WIFI";
}

/* Écrit dans le canal des listes ; false si la radio a demandé autre chose */
static bool out(uint8_t gen, const char *s)
{
    size_t len = strlen(s);
    while (len) {
        int n = list_gen == gen ? chan_write(BL_CH_LIST, gen, (const uint8_t *)s, len) : -1;
        if (n < 0)
            return false;
        s += n;
        len -= (size_t)n;
        if (len)
            vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

typedef struct {
    uint8_t gen;
    int dropped;
} emit_t;

static void emit(void *ctx, const rpapi_item_t *it)
{
    emit_t *e = ctx;
    const char *url = it->url[0] ? it->url : it->page;
    if (strlen(url) >= URL_MAX) {
        e->dropped++;
        return;
    }
    xSemaphoreTake(store_lock, portMAX_DELAY);
    uint32_t id = next_id++;
    entry_t *s = &store[id % STORE];
    s->id = id;
    s->duration = it->duration;
    s->page = !it->url[0];
    strlcpy(s->url, url, sizeof s->url);
    strlcpy(s->show_url, strlen(it->show_url) < sizeof s->show_url ? it->show_url : "", sizeof s->show_url);
    xSemaphoreGive(store_lock);
    char show[64], title[160], line[300];
    rpapi_clean(show, sizeof show, it->show);
    rpapi_clean(title, sizeof title, it->title);
    snprintf(line, sizeof line, "I\t%" PRIu32 "\t%" PRId64 "\t%" PRIu32 "\t%d\t%s\t%s\n", id, it->start, it->duration,
             s->show_url[0] != 0, show, title);
    out(e->gen, line);
}

static esp_http_client_handle_t api;

static void api_close(void)
{
    if (api)
        esp_http_client_cleanup(api);
    api = NULL;
}

/* Envoie la demande et lit la réponse (à libérer). NULL : *err dit pourquoi. La connexion reste
 * ouverte d'une demande à la suivante : pas de nouvelle négociation TLS pour chaque tranche. */
static char *api_post(const char *body, uint8_t gen, const char **err)
{
    char *buf = NULL;
    TickType_t t0 = xTaskGetTickCount();
    int64_t h = -1;
    *err = "API";
    if (key_changed) {
        key_changed = false;
        api_close();
    }
    for (int attempt = 0; attempt < 2 && h < 0; attempt++) {
        bool reused = api != NULL;
        if (!api) {
            esp_http_client_config_t cfg = {
                .url = API_URL,
                .method = HTTP_METHOD_POST,
                .crt_bundle_attach = esp_crt_bundle_attach,
                .buffer_size = 2048,
                .buffer_size_tx = 1024,
                .keep_alive_enable = true,
            };
            api = esp_http_client_init(&cfg);
            if (!api)
                return NULL;
            esp_http_client_set_header(api, "Content-Type", "application/json");
            esp_http_client_set_header(api, "x-token", api_key);
        }
        esp_http_client_set_timeout_ms(api, 15000);
        int len = (int)strlen(body);
        if (esp_http_client_open(api, len) == ESP_OK && esp_http_client_write(api, body, len) == len) {
            /* Attente par petits pas : changer de journée n'attend pas la fin de la demande en cours */
            esp_http_client_set_timeout_ms(api, 500);
            t0 = xTaskGetTickCount();
            while ((h = esp_http_client_fetch_headers(api)) == -ESP_ERR_HTTP_EAGAIN)
                if (list_gen != gen || xTaskGetTickCount() - t0 > pdMS_TO_TICKS(API_TIMEOUT_MS))
                    break;
            if (h >= 0)
                break;
        }
        api_close();
        /* un second essai seulement si la connexion, gardée ouverte, avait été fermée entre-temps
         * par le serveur */
        if (!reused || h == -ESP_ERR_HTTP_EAGAIN)
            return NULL;
    }
    if (h < 0)
        return NULL;
    api_calls++;
    int status = esp_http_client_get_status_code(api);
    size_t cap = 32768, got = 0;
    buf = ext_malloc(cap + 1);
    bool done = false;
    while (buf && !done) {
        if (got == cap) {
            char *p = cap < API_MAX ? heap_caps_realloc(buf, cap * 2 + 1, MALLOC_CAP_SPIRAM) : NULL;
            if (!p)
                break;
            buf = p;
            cap *= 2;
        }
        int n = esp_http_client_read(api, buf + got, (int)(cap - got));
        if (n == -ESP_ERR_HTTP_EAGAIN) {
            if (list_gen != gen || xTaskGetTickCount() - t0 > pdMS_TO_TICKS(API_TIMEOUT_MS))
                break;
            continue;
        }
        if (n < 0)
            break;
        got += (size_t)n;
        done = n == 0 || esp_http_client_is_complete_data_received(api);
    }
    if (buf)
        buf[got] = 0;
    if (!done || status != 200) {
        ESP_LOGW(TAG, "API : statut %d, %u octets%s", status, (unsigned)got, done ? "" : ", réponse incomplète");
        *err = status == 401 || status == 403 ? "KEY" : status == 429 ? "QUOTA" : "API";
        free(buf);
        api_close();
        return NULL;
    }
    ESP_LOGI(TAG, "API : %u octets en %" PRIu32 " ms, demande n° %" PRIu32, (unsigned)got,
             (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount() - t0), api_calls);
    return buf;
}

/* ---------------------------------------------------------------- épisodes d'une émission */

/* Lit une adresse du site en entier (texte terminé par un zéro, à libérer). NULL si le site ne
 * répond pas comme attendu dans le temps donné, ou si la radio a demandé autre chose entre-temps :
 * passé la connexion, l'attente se fait par pas d'une demi-seconde, comme pour l'API. */
static char *site_get(const char *url, uint8_t gen, uint32_t budget_ms)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .timeout_ms = 10000,
        .user_agent = "radio-reveil (ESP32)",
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    size_t cap = 65536, got = 0;
    char *buf = c ? ext_malloc(cap + 1) : NULL;
    bool done = false;
    TickType_t t0 = xTaskGetTickCount();
#define SITE_LATE() (list_gen != gen || xTaskGetTickCount() - t0 > pdMS_TO_TICKS(budget_ms))
    if (c)
        esp_http_client_set_header(c, "Accept-Encoding", "identity");    /* le client ne sait pas décompresser */
    for (int hop = 0; buf && hop < 3 && !SITE_LATE(); hop++) {
        int64_t h;
        esp_http_client_set_timeout_ms(c, 10000);
        if (esp_http_client_open(c, 0) != ESP_OK)
            break;
        esp_http_client_set_timeout_ms(c, 500);
        while ((h = esp_http_client_fetch_headers(c)) == -ESP_ERR_HTTP_EAGAIN)
            if (SITE_LATE())
                break;
        if (h < 0)
            break;
        int status = esp_http_client_get_status_code(c);
        if (status >= 301 && status <= 308 && status != 304) {
            esp_err_t e = esp_http_client_set_redirection(c);
            esp_http_client_close(c);
            if (e != ESP_OK)
                break;
            continue;
        }
        if (status != 200) {
            ESP_LOGW(TAG, "site : statut %d", status);
            break;
        }
        while (!SITE_LATE()) {
            if (got == cap) {
                char *p = cap < SITE_MAX ? heap_caps_realloc(buf, cap * 2 + 1, MALLOC_CAP_SPIRAM) : NULL;
                if (!p)
                    break;
                buf = p;
                cap *= 2;
            }
            int n = esp_http_client_read(c, buf + got, (int)(cap - got));
            if (n == -ESP_ERR_HTTP_EAGAIN)
                continue;
            if (n < 0)
                break;
            if (n == 0) {
                done = esp_http_client_is_complete_data_received(c);
                break;
            }
            got += (size_t)n;
        }
        break;
    }
#undef SITE_LATE
    if (c) {
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    if (!done) {
        ESP_LOGW(TAG, "site : liste non reçue (%u octets)", (unsigned)got);
        free(buf);
        return NULL;
    }
    buf[got] = 0;
    ESP_LOGI(TAG, "site : %u octets en %" PRIu32 " ms", (unsigned)got, (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount() - t0));
    return buf;
}

static void emit_rows(emit_t *e, const rpapi_rows_t *l)
{
    for (int i = 0; i < l->n; i++) {
        const rpapi_row_t *r = &l->rows[i];
        if (!r->url[0])
            continue;
        rpapi_item_t it = {.start = r->start, .duration = r->duration, .show = "", .title = r->title,
                           .url = r->page ? "" : r->url, .page = r->page ? r->url : "", .show_url = ""};
        emit(e, &it);
    }
}

/* Épisodes d'une émission, pour une radio qui lit l'AAC : la liste du site de Radio France, complétée
 * par celle de l'Open API. Le site a tous les épisodes qui ont une page, rediffusions et années
 * passées comprises ; l'API donne en MP3 ceux qui n'en ont pas (certains journaux, parfois le
 * dernier épisode). `url` est l'adresse de la page `page` de la liste du site ; `t0`, le moment où
 * la demande de la radio a été prise.
 *
 * Première page : l'API d'abord. Si elle donne tout en MP3, on s'en tient à elle, comme avant, et
 * la suite viendra d'elle aussi. Sinon on lit le site et rpapi_rows_pick réunit les deux listes et
 * choisit. Pages suivantes (« #N ») : le site seul, six fois plus rapide.
 *
 * Retourne true une fois la liste écrite (`res` : épisodes sans fichier et suite) ; sinon `*err`
 * dit pourquoi, NULL si la radio a demandé autre chose entre-temps. */
static bool show_job(const job_t *j, const char *show_url, const char *url, unsigned page, TickType_t t0, emit_t *e,
                     rpapi_result_t *res, const char **err)
{
    static char body[512];               /* hors de la pile ; une seule tâche fait les listes */
    rpapi_rows_t api_rows = {.rows = ext_malloc(RPAPI_ROWS * sizeof(rpapi_row_t))};
    rpapi_rows_t site = {.rows = ext_malloc(RPAPI_ROWS * sizeof(rpapi_row_t))};
    rpapi_result_t ra = {0}, rs = {0};
    bool api_ok = false, site_ok = false, sent = false;
    const char *api_err = "API";
    char *json;
    *err = "MEM";
    if (!api_rows.rows || !site.rows)
        goto end;
    *err = NULL;
    if (page == 1 && rpapi_show_query(body, sizeof body, show_url, "")) {
        json = api_post(body, j->gen, &api_err);
        if (json) {
            api_ok = rpapi_show_parse(json, true, rpapi_rows_add, &api_rows, &ra);
            free(json);
        }
        if (list_gen != j->gen)
            goto end;
    }
    bool all_mp3 = api_ok && api_rows.n > 0 && !ra.hidden && !api_rows.dropped && api_rows.mp3 == api_rows.n;
    uint32_t spent = pdTICKS_TO_MS(xTaskGetTickCount() - t0);
    /* une API très lente a pu prendre presque tout le temps que la radio accorde : on s'en tient
     * alors à sa liste plutôt que de répondre trop tard */
    if (!all_mp3 && spent + 2000 < JOB_MS) {
        json = site_get(url, j->gen, JOB_MS - spent < SITE_MS ? JOB_MS - spent : SITE_MS);
        if (json) {
            site_ok = rpapi_site_parse(json, page, true, rpapi_rows_add, &site, &rs);
            free(json);
        }
        if (list_gen != j->gen)
            goto end;
    }
    const rpapi_rows_t *l = rpapi_rows_pick(site_ok ? &site : NULL, &rs, api_ok ? &api_rows : NULL, &ra, res);
    if (!l || (page == 1 && !api_ok && !res->items)) {
        /* rien à montrer et l'API n'a pas répondu : c'est sa panne qu'il faut dire (clé refusée,
         * quota), pas « aucun épisode » */
        *err = page == 1 ? api_err : "API";
        goto end;
    }
    ESP_LOGI(TAG, "épisodes, page %u : %d à écouter, %d sans fichier, liste %s", page, res->items, res->hidden,
             l == &site ? (api_ok ? "du site complétée par l'API" : "du site") : all_mp3 ? "de l'API, toute en MP3" : "de l'API");
    emit_rows(e, l);
    sent = true;
end:
    free(api_rows.rows);
    free(site.rows);
    return sent;
}

static void run_job(const job_t *j)
{
    const char *err = NULL;
    TickType_t t0 = xTaskGetTickCount();
    static char site_url[RPAPI_SITE_URL];        /* hors de la pile */
    char body[512], line[64], show_url[SHOW_URL] = "", *json = NULL;
    bool ok = false;
    unsigned site_page = 0;
    emit_t e = {.gen = j->gen};
    rpapi_result_t res = {0};
    if (!store) {
        err = "MEM";
    } else if (!key_load()) {
        err = "NOKEY";
    } else if (j->show) {
        if (j->by_url) {
            strlcpy(show_url, j->url, sizeof show_url);
        } else {
            xSemaphoreTake(store_lock, portMAX_DELAY);
            if (store[j->id % STORE].id == j->id)
                strlcpy(show_url, store[j->id % STORE].show_url, sizeof show_url);
            xSemaphoreGive(store_lock);
        }
        /* une suite « #N » désigne une page de la liste du site ; toute autre vient de l'Open API */
        site_page = cap_pages ? rpapi_site_page(j->cursor) : 0;
        if (site_page && !rpapi_site_url(site_url, sizeof site_url, show_url, site_page))
            site_page = 0;
        if (!rpapi_show_query(body, sizeof body, show_url, site_page ? "" : j->cursor))
            err = "GONE";
    } else if (!rpapi_day_query(body, sizeof body, j->station, j->start, j->end)) {
        err = "API";
    }
    if (!err) {
        net_result_t r = net_up(20000);
        if (r != NET_OK) {
            err = net_error(r);
        } else if (site_page) {
            out(j->gen, "U\t");
            out(j->gen, show_url);
            out(j->gen, "\n");
            ok = show_job(j, show_url, site_url, site_page, t0, &e, &res, &err);
            if (!ok && !err)
                return;          /* la radio a demandé autre chose entre-temps */
        } else {
            json = api_post(body, j->gen, &err);
        }
    }
    if (json) {
        if (j->show) {
            /* l'adresse de l'émission d'abord : c'est elle que la radio garde dans ses favoris */
            out(j->gen, "U\t");
            out(j->gen, show_url);
            out(j->gen, "\n");
        }
        ok = j->show ? rpapi_show_parse(json, cap_pages, emit, &e, &res)
                     : rpapi_day_parse(json, j->start, j->end, cap_pages, emit, &e, &res);
        if (!ok) {
            err = "API";
            ESP_LOGW(TAG, "réponse inattendue : %.160s", json);
        }
        free(json);
    }
    if (list_gen != j->gen)
        return;                  /* la radio a demandé autre chose entre-temps */
    if (ok)
        snprintf(line, sizeof line, "N\t%d\t%s\n", res.hidden + e.dropped, res.cursor);
    else
        snprintf(line, sizeof line, "E\t%s\n", err ? err : "API");
    if (out(j->gen, line))
        chan_finish(BL_CH_LIST, j->gen);
}

/* ---------------------------------------------------------------- recherche par mots */

/* L'Open API n'a pas de recherche. Le modem lit donc la liste des émissions de la station, cent par
 * demande (une quinzaine de demandes pour France Inter), et cherche dans les titres. La liste est
 * gardée tant que le modem reste allumé : les recherches suivantes ne demandent plus rien. Les
 * émissions trouvées partent au fil de la lecture. */
#define IDX_BYTES (384u * 1024u)
#define IDX_SHOWS 4096
#define IDX_PAGES 45
#define FIND_MAX 60              /* émissions rendues par recherche */

static struct {
    char station[32];
    char *text;                  /* « titre\0adresse\0 », à la suite */
    uint32_t *at;                /* début de chaque émission dans `text` */
    uint32_t used;
    uint16_t count, pages;
    bool complete;
    char cursor[RPAPI_CURSOR_MAX];   /* page suivante à demander */
} idx;

typedef struct {
    uint8_t gen;
    int found;
    bool full;                   /* plus de FIND_MAX émissions : la suite n'est pas rendue */
    char q[64];
} find_t;

static void find_emit(find_t *f, const char *title, const char *url)
{
    char folded[200], show[REPLAY_TITLE], line[REPLAY_TITLE + 32];
    rpapi_fold(folded, sizeof folded, title);
    if (!rpapi_match(folded, f->q))
        return;
    if (f->found >= FIND_MAX) {
        f->full = true;
        return;
    }
    f->found++;
    xSemaphoreTake(store_lock, portMAX_DELAY);
    uint32_t id = next_id++;
    entry_t *s = &store[id % STORE];
    s->id = id;
    s->duration = 0;
    s->page = false;
    s->url[0] = 0;               /* une émission, pas un fichier : seuls ses épisodes se demandent */
    strlcpy(s->show_url, url, sizeof s->show_url);
    xSemaphoreGive(store_lock);
    rpapi_clean(show, sizeof show, title);
    snprintf(line, sizeof line, "S\t%" PRIu32 "\t%s\n", id, show);
    out(f->gen, line);
}

static void idx_add(void *ctx, const char *title, const char *url)
{
    size_t a = strlen(title) + 1, b = strlen(url) + 1;
    if (b > sizeof ((entry_t *)0)->show_url)
        return;
    if (idx.count >= IDX_SHOWS || idx.used + a + b > IDX_BYTES) {
        idx.complete = true;     /* liste démesurée : on s'en tient au début */
        return;
    }
    idx.at[idx.count++] = idx.used;
    memcpy(idx.text + idx.used, title, a);
    memcpy(idx.text + idx.used + a, url, b);
    idx.used += (uint32_t)(a + b);
    find_emit(ctx, title, url);
}

static void run_find(const job_t *j)
{
    find_t f = {.gen = j->gen};
    const char *err = NULL;
    char body[320], line[64];
    rpapi_fold(f.q, sizeof f.q, find_query);
    if (!idx.text) {
        idx.text = ext_malloc(IDX_BYTES);
        idx.at = ext_malloc(IDX_SHOWS * sizeof *idx.at);
    }
    if (!store || !idx.text || !idx.at) {
        err = "MEM";
    } else if (!key_load()) {
        err = "NOKEY";
    } else if (!f.q[0]) {
        err = "API";
    } else if (strcmp(idx.station, j->station)) {
        idx.count = idx.pages = 0;
        idx.used = 0;
        idx.complete = false;
        idx.cursor[0] = 0;
        strlcpy(idx.station, j->station, sizeof idx.station);
    }
    /* ce qui est déjà connu, puis la suite de la liste, page par page */
    for (int i = 0; !err && i < idx.count && list_gen == j->gen; i++) {
        const char *title = idx.text + idx.at[i];
        find_emit(&f, title, title + strlen(title) + 1);
    }
    while (!err && !idx.complete && list_gen == j->gen) {
        char next[RPAPI_CURSOR_MAX];
        int n = 0;
        if (!rpapi_shows_query(body, sizeof body, j->station, idx.cursor)) {
            err = "API";
            break;
        }
        net_result_t r = net_up(20000);
        if (r != NET_OK) {
            err = net_error(r);
            break;
        }
        char *json = api_post(body, j->gen, &err);
        if (!json)
            break;
        err = NULL;
        bool ok = rpapi_shows_parse(json, idx_add, &f, &n, next, sizeof next);
        if (!ok)
            ESP_LOGW(TAG, "réponse inattendue : %.160s", json);
        free(json);
        if (!ok) {
            err = "API";
            break;
        }
        strlcpy(idx.cursor, next, sizeof idx.cursor);
        if (!next[0] || ++idx.pages >= IDX_PAGES)
            idx.complete = true;
        /* avancement : la radio sait que le modem cherche encore */
        snprintf(line, sizeof line, "P\t%u\n", idx.count);
        out(j->gen, line);
    }
    if (list_gen != j->gen)
        return;
    if (err)
        snprintf(line, sizeof line, "E\t%s\n", err);
    else
        snprintf(line, sizeof line, "N\t0\t%s\n", f.full ? "+" : "");
    if (out(j->gen, line))
        chan_finish(BL_CH_LIST, j->gen);
}

/* ---------------------------------------------------------------- radios en ligne : annuaire */

#define WEB_AGENT "radio-reveil (ESP32)"     /* l'annuaire demande aux programmes de dire qui ils sont */
#define WEB_MS 30000             /* temps laissé à l'annuaire, serveurs de rechange compris */

static void web_emit(void *ctx, const wradio_station_t *st)
{
    char line[WRADIO_LINE_MAX];
    if (wradio_line(line, sizeof line, st))
        out(*(const uint8_t *)ctx, line);
}

/* Interroge un serveur de l'annuaire et envoie à la radio les stations que le poste sait lire, au
 * fil de la réponse (250 Ko pour 200 stations : elle n'est jamais gardée). Retourne true si la liste
 * a été lue jusqu'au bout, ou jusqu'à en avoir assez. */
static bool web_ask(const char *host, const char *path, uint8_t gen, TickType_t t0, wradio_parse_t *ps)
{
    static char url[WRADIO_PATH_MAX + 64];       /* hors de la pile ; une seule tâche fait les listes */
    snprintf(url, sizeof url, "https://%s%s", host, path);
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .timeout_ms = 8000,
        .user_agent = WEB_AGENT,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    char *buf = malloc(1024);
    bool ok = false;
    if (c && buf) {
        /* texte brut : le client ne sait pas décompresser */
        esp_http_client_set_header(c, "Accept-Encoding", "identity");
        if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
            int status = esp_http_client_get_status_code(c), n = 0;
            bool more = status == 200;
            if (!more)
                ESP_LOGW(TAG, "annuaire %s : statut %d", host, status);
            while (more && list_gen == gen && xTaskGetTickCount() - t0 < pdMS_TO_TICKS(WEB_MS) &&
                   (n = esp_http_client_read(c, buf, 1024)) > 0)
                more = wradio_parse_feed(ps, buf, (size_t)n, web_emit, &gen);
            ok = status == 200 && !ps->bad && (ps->closed || ps->more);
        } else {
            ESP_LOGW(TAG, "annuaire %s : injoignable", host);
        }
    }
    if (c) {
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    free(buf);
    return ok;
}

static void run_web(const job_t *j)
{
    /* 4 Ko : hors de la pile, et hors de la mémoire interne (memoire.h) */
    wradio_parse_t *ps = malloc(sizeof *ps);
    static char path[WRADIO_PATH_MAX];
    static uint8_t first;            /* serveur qui a répondu la dernière fois : on recommence par lui */
    char line[48];
    const char *err = NULL;
    bool done = false;
    TickType_t t0 = xTaskGetTickCount();
    if (!ps || !store) {
        err = "MEM";
    } else if (!wradio_search_path(path, sizeof path, j->top ? "" : j->url, j->top ? j->station : "")) {
        err = "DIR";
    } else {
        net_result_t r = net_up(20000);
        if (r != NET_OK)
            err = net_error(r);
    }
    for (int i = 0; !err && !done && i < WRADIO_HOSTS && list_gen == j->gen; i++) {
        int h = (first + i) % WRADIO_HOSTS;
        wradio_parse_init(ps);
        done = web_ask(wradio_hosts[h], path, j->gen, t0, ps);
        if (!done && ps->found) {
            /* coupée en route : ce qui est parti vers la radio reste, et on le dit incomplet. Un
             * autre serveur rendrait les mêmes stations une seconde fois. */
            ps->more = true;
            done = true;
        }
        if (done)
            first = (uint8_t)h;
        else if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(WEB_MS))
            break;
    }
    if (list_gen != j->gen) {
        free(ps);
        return;                  /* la radio a demandé autre chose entre-temps */
    }
    if (done)
        ESP_LOGI(TAG, "annuaire : %d stations, %d écartées%s, en %" PRIu32 " ms", ps->found, ps->unplayable,
                 ps->more ? ", davantage" : "", (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount() - t0));
    if (err)
        snprintf(line, sizeof line, "E\t%s\n", err);
    else if (!done)
        snprintf(line, sizeof line, "E\tDIR\n");
    else
        snprintf(line, sizeof line, "N\t%d\t%s\n", ps->unplayable, ps->more ? "+" : "");
    free(ps);
    if (out(j->gen, line))
        chan_finish(BL_CH_LIST, j->gen);
}

static void list_task(void *arg)
{
    static job_t j;              /* hors de la pile : la demande porte l'adresse d'une émission */
    for (;;) {
        if (xQueueReceive(job_q, &j, pdMS_TO_TICKS(1000)) == pdTRUE) {
            if (j.gen != list_gen)
                continue;
            listing = true;
            if (j.web)
                run_web(&j);
            else if (j.find)
                run_find(&j);
            else
                run_job(&j);
            last_use = xTaskGetTickCount();
            listing = false;
        } else if (!playing && xTaskGetTickCount() - last_use > pdMS_TO_TICKS(WIFI_IDLE_MS)) {
            /* la page de configuration tient le Wi-Fi allumé un quart d'heure après son dernier usage */
            TickType_t hold = hold_until;
            if (hold && (int32_t)(xTaskGetTickCount() - hold) < 0)
                continue;
            hold_until = 0;
            api_close();
            net_down();
        }
    }
}

/* ---------------------------------------------------------------- écoute */

static esp_http_client_handle_t http;
static uint32_t range_total;             /* taille du fichier, lue dans la réponse */

/* Émission en cours : gardé d'un déplacement à l'autre, qui ne coûte alors qu'une demande */
static struct {
    uint32_t id;
    bool direct;                         /* `url` est l'adresse finale, après les redirections */
    char url[1200], origin[RPAPI_MEDIA_MAX];
    uint32_t head, total, rate;          /* en-tête ID3, taille, octets par seconde */
    bool m4a;                            /* fichier M4A : ses trames AAC partent une à une, en ADTS */
    m4a_t tab;                           /* tables du fichier M4A (mémoire externe) */
} src;
static uint8_t *frame_buf;               /* une trame AAC et son en-tête */

/* Oublie l'émission en cours et rend la mémoire de ses tables */
static void src_reset(void)
{
    free(src.tab.sizes);
    free(src.tab.chunks);
    memset(&src, 0, sizeof src);
}

static esp_err_t on_http(esp_http_client_event_t *ev)
{
    if (ev->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(ev->header_key, "Content-Range")) {
        const char *s = strchr(ev->header_value, '/');
        range_total = s ? (uint32_t)strtoul(s + 1, NULL, 10) : 0;
    }
    return ESP_OK;
}

/* Ouvre le fichier à l'octet `from` (jusqu'à `to`, ou la fin si to = 0), en suivant les redirections */
static bool open_range(uint32_t from, uint32_t to)
{
    char range[40];
    if (net_up(20000) != NET_OK)
        return false;
    if (!http) {
        esp_http_client_config_t cfg = {
            .url = src.url,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = on_http,
            .buffer_size = 2048,
            .buffer_size_tx = 2048,
            .keep_alive_enable = true,
            .disable_auto_redirect = true,
        };
        http = esp_http_client_init(&cfg);
        if (!http)
            return false;
    } else {
        esp_http_client_set_url(http, src.url);
    }
    if (to)
        snprintf(range, sizeof range, "bytes=%" PRIu32 "-%" PRIu32, from, to);
    else
        snprintf(range, sizeof range, "bytes=%" PRIu32 "-", from);
    esp_http_client_set_header(http, "Range", range);
    esp_http_client_set_timeout_ms(http, 10000);
    bool retried = false;
    for (int hop = 0; hop < 8; hop++) {
        if (esp_http_client_open(http, 0) != ESP_OK || esp_http_client_fetch_headers(http) < 0) {
            esp_http_client_close(http);
            if (retried)
                return false;
            retried = true;              /* connexion gardée, fermée par le serveur */
            continue;
        }
        int status = esp_http_client_get_status_code(http);
        if (status >= 301 && status <= 308 && status != 304) {
            esp_err_t e = esp_http_client_set_redirection(http);
            esp_http_client_close(http);
            if (e != ESP_OK)
                return false;
            continue;
        }
        if (status == 206) {
            if (!src.direct && esp_http_client_get_url(http, src.url, sizeof src.url) == ESP_OK)
                src.direct = true;
            return true;
        }
        esp_http_client_close(http);
        ESP_LOGW(TAG, "fichier : statut %d", status);
        if (!src.direct)
            return false;
        /* adresse finale périmée : repartir de celle de l'API */
        src.direct = false;
        strlcpy(src.url, src.origin, sizeof src.url);
        esp_http_client_set_url(http, src.url);
    }
    return false;
}

static bool read_exact(uint8_t *buf, int n)
{
    int got = 0;
    while (got < n) {
        int r = esp_http_client_read(http, (char *)buf + got, n - got);
        if (r <= 0)
            return false;
        got += r;
    }
    return true;
}

/* La radio veut-elle toujours ce flux ? */
static bool wanted(const play_t *p);

/* Page d'une diffusion sur le site de Radio France : on la lit jusqu'à l'adresse de son fichier
 * audio, puis on raccroche. Retourne le genre du fichier, son adresse dans `media` ; ou
 * RPAPI_MEDIA_NONE, et `*reached` dit si la page a bien été lue (elle n'a alors pas de son). */
static rpapi_media_t resolve(const play_t *p, const char *page, char *media, size_t size, bool *reached)
{
    static rpapi_scan_t scan;            /* hors de la pile */
    rpapi_media_t kind = RPAPI_MEDIA_NONE;
    *reached = false;
    esp_http_client_config_t cfg = {
        .url = page,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .timeout_ms = 10000,
        .user_agent = "radio-reveil (ESP32)",
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    char *buf = malloc(1024);
    if (!c || !buf) {
        free(buf);
        if (c)
            esp_http_client_cleanup(c);
        return kind;
    }
    /* texte brut : le client ne sait pas décompresser */
    esp_http_client_set_header(c, "Accept-Encoding", "identity");
    rpapi_scan_init(&scan);
    for (int hop = 0; hop < 5 && wanted(p); hop++) {
        if (esp_http_client_open(c, 0) != ESP_OK || esp_http_client_fetch_headers(c) < 0)
            break;
        int status = esp_http_client_get_status_code(c);
        if (status >= 301 && status <= 308 && status != 304) {      /* franceinter.fr renvoie à radiofrance.fr */
            esp_err_t e = esp_http_client_set_redirection(c);
            esp_http_client_close(c);
            if (e != ESP_OK)
                break;
            continue;
        }
        if (status != 200) {
            ESP_LOGW(TAG, "page : statut %d", status);
            *reached = status == 404 || status == 410;      /* diffusion retirée du site */
            break;
        }
        uint32_t got = 0;
        int n = 0;
        while (kind == RPAPI_MEDIA_NONE && got < PAGE_MAX && wanted(p) && (n = esp_http_client_read(c, buf, 1024)) > 0) {
            kind = rpapi_scan(&scan, buf, (size_t)n);
            got += (uint32_t)n;
        }
        /* lue jusqu'au bout (ou assez loin) sans y trouver de son : elle n'en a pas */
        *reached = kind != RPAPI_MEDIA_NONE || n == 0 || got >= PAGE_MAX;
        ESP_LOGI(TAG, "page : %" PRIu32 " octets lus, %s", got,
                 kind == RPAPI_MEDIA_M4A ? "fichier M4A" : kind == RPAPI_MEDIA_MP3 ? "fichier MP3" : "pas de fichier");
        break;
    }
    if (kind != RPAPI_MEDIA_NONE && strlen(scan.url) < size)
        strlcpy(media, scan.url, size);
    else
        kind = RPAPI_MEDIA_NONE;
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    free(buf);
    return kind;
}

/* Première écoute d'un fichier M4A : sa table (`moov`), d'où viennent la taille et la place de
 * chaque trame. Elle est le plus souvent en tête du fichier, parfois à la fin : on la trouve en
 * lisant l'en-tête de chaque boîte de premier niveau. NULL : tout va bien ; sinon le code d'erreur. */
static const char *open_m4a(const play_t *p)
{
    uint8_t h[16];
    uint64_t off = 0, size = 0;
    uint32_t type = 0;
    for (int i = 0; ; i++) {
        if (i == 16)
            return "FORMAT";                        /* seize boîtes sans table : ce n'est pas un fichier pour nous */
        if (!wanted(p) || !open_range((uint32_t)off, (uint32_t)off + 15) || !read_exact(h, 16) || !range_total)
            return "FILE";
        if (!m4a_box(h, &size, &type))
            return "FORMAT";
        if (!size)
            size = range_total - off;               /* boîte qui va jusqu'à la fin du fichier */
        if (type == M4A_TYPE('m', 'o', 'o', 'v'))
            break;
        off += size;
        if (off + 16 > range_total)
            return "FORMAT";                        /* pas de table dans ce fichier */
    }
    src.total = range_total;
    if (size < 16 || size > MOOV_MAX || off + size > src.total) {
        ESP_LOGW(TAG, "M4A : table de %" PRIu64 " octets", size);
        return "FORMAT";
    }
    uint8_t *moov = ext_malloc((size_t)size);
    if (!moov)
        return "MEM";
    bool ok = open_range((uint32_t)off, (uint32_t)(off + size - 1));
    for (uint32_t got = 0; ok && got < size;) {
        uint32_t n = size - got > 4096 ? 4096 : (uint32_t)(size - got);
        ok = wanted(p) && read_exact(moov + got, (int)n);
        got += n;
    }
    esp_http_client_close(http);
    if (!ok) {
        free(moov);
        return "FILE";
    }
    const char *err = m4a_parse(moov, (uint32_t)size, src.total, &src.tab, ext_malloc);
    if (err) {
        ESP_LOGW(TAG, "M4A : %s", err);
        free(moov);
        free(src.tab.chunks);
        memset(&src.tab, 0, sizeof src.tab);
        return strstr(err, "mémoire") ? "MEM" : "FORMAT";
    }
    /* le tampon ne garde que les tailles des trames, tassées à son début */
    uint8_t *less = heap_caps_realloc(moov, (size_t)src.tab.frames * 2, MALLOC_CAP_SPIRAM);
    if (less)
        src.tab.sizes = (uint16_t *)(void *)less;
    if (!frame_buf)
        frame_buf = ext_malloc(M4A_FRAME_MAX + M4A_ADTS_HEADER);
    if (!frame_buf)
        return "MEM";
    src.m4a = true;
    ESP_LOGI(TAG, "M4A : %" PRIu32 " trames, %" PRIu32 " Hz, %u voie(s), %" PRIu32 " s, table de %" PRIu64 " octets à l'octet %" PRIu64,
             src.tab.frames, src.tab.rate, src.tab.channels, m4a_duration(&src.tab), size, off);
    return NULL;
}

/* Première écoute d'une émission : où commence le son, et à quel débit */
static bool probe(uint32_t duration)
{
    uint8_t h[10];
    if (!open_range(0, 9) || !read_exact(h, 10) || !range_total)
        return false;
    src.total = range_total;
    src.head = rpapi_id3_size(h);
    if (src.head + 4 >= src.total)
        src.head = 0;
    if (!open_range(src.head, src.head + 3) || !read_exact(h, 4))
        return false;
    src.rate = rpapi_mp3_rate(h);
    if (!src.rate)
        src.rate = duration ? (src.total - src.head) / duration : 16000;
    if (src.rate < 1000)
        src.rate = 16000;        /* durée de la grille sans rapport avec le fichier : débit habituel */
    ESP_LOGI(TAG, "fichier : %" PRIu32 " octets dont %" PRIu32 " d'en-tête, %" PRIu32 " octets/s", src.total, src.head,
             src.rate);
    return src.rate >= 1000;
}

static bool wanted(const play_t *p)
{
    return play_gen == p->gen;
}

/* Dépose des octets dans le canal du son, en attendant que la radio fasse de la place ; false si
 * elle a demandé autre chose */
static bool send_audio(const play_t *p, const uint8_t *data, size_t len)
{
    for (size_t off = 0; off < len;) {
        int w = wanted(p) ? chan_write(BL_CH_AUDIO, p->gen, data + off, len - off) : -1;
        if (w < 0)
            return false;
        off += (size_t)w;
        if (!w)
            vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

/* Attend `ms`, moins si la radio demande autre chose */
static void wait_wanted(const play_t *p, uint32_t ms)
{
    for (uint32_t t = 0; t < ms && wanted(p); t += 50)
        vTaskDelay(pdMS_TO_TICKS(50));
}

/* Envoie les trames AAC d'un fichier M4A à partir de la seconde demandée, chacune précédée de son
 * en-tête ADTS. Elles se suivent dans le fichier, par groupes : une demande par plage d'octets tant
 * qu'elles se suivent, une autre quand le groupe suivant est ailleurs ou que le serveur a raccroché. */
static void play_m4a(const play_t *p)
{
    const m4a_t *t = &src.tab;
    uint32_t f = m4a_frame_at(t, p->sec);
    int fails = 0;
    while (wanted(p) && f < t->frames) {
        bool progress = false;
        uint32_t pos = m4a_offset(t, f);
        if (open_range(pos, 0)) {
            while (wanted(p) && f < t->frames) {
                if (progress && !m4a_contiguous(t, f)) {
                    /* Groupe suivant un peu plus loin (autre chose entre les deux, comme une image) :
                     * ce qui les sépare est lu et jeté, la connexion est gardée. Loin, ou en
                     * arrière : nouvelle demande. Les fichiers de Radio France n'ont pas de trou. */
                    uint32_t next = m4a_offset(t, f);
                    if (next < pos || next - pos > M4A_FRAME_MAX)
                        break;
                    if (next > pos && !read_exact(frame_buf, (int)(next - pos)))
                        break;
                    pos = next;
                }
                uint32_t n = t->sizes[f];
                m4a_adts(t, n, frame_buf);
                /* une trame part entière ou pas du tout : la radio ne reçoit jamais de morceau */
                if (!read_exact(frame_buf + M4A_ADTS_HEADER, (int)n) || !send_audio(p, frame_buf, n + M4A_ADTS_HEADER))
                    break;
                pos += n;
                f++;
                progress = true;
            }
        }
        esp_http_client_close(http);
        if (progress) {
            fails = 0;
        } else if (wanted(p)) {
            if (++fails > 6) {
                link_event("RP ERR %u FILE", p->gen);
                return;
            }
            ESP_LOGW(TAG, "reprise n° %d à la trame %" PRIu32, fails, f);
            wait_wanted(p, 500u << fails);
        }
    }
    if (wanted(p))
        chan_finish(BL_CH_AUDIO, p->gen);
}

static void play(const play_t *p, uint8_t *buf, size_t size)
{
    entry_t e = {0};
    if (store) {
        xSemaphoreTake(store_lock, portMAX_DELAY);
        if (store[p->id % STORE].id == p->id)
            e = store[p->id % STORE];
        xSemaphoreGive(store_lock);
    }
    if (!e.url[0]) {
        link_event("RP ERR %u GONE", p->gen);
        return;
    }
    net_result_t r = net_up(20000);
    if (r != NET_OK) {
        link_event("RP ERR %u %s", p->gen, net_error(r));
        return;
    }
    if (src.id != p->id || !src.rate) {
        /* Première écoute de cette émission : l'adresse de son fichier (donnée par l'API, ou à lire
         * dans la page de la diffusion), puis ce qu'il faut savoir du fichier pour s'y déplacer */
        const char *err = NULL;
        rpapi_media_t kind = RPAPI_MEDIA_MP3;
        src_reset();
        src.id = p->id;
        if (e.page) {
            bool reached = false;
            kind = RPAPI_MEDIA_NONE;
            for (int i = 0; i < 3 && kind == RPAPI_MEDIA_NONE && !reached && wanted(p); i++)
                kind = resolve(p, e.url, src.origin, sizeof src.origin, &reached);
            if (kind == RPAPI_MEDIA_NONE)
                err = reached ? "NOAUDIO" : "FILE";
        } else {
            strlcpy(src.origin, e.url, sizeof src.origin);
        }
        strlcpy(src.url, src.origin, sizeof src.url);
        if (!err && kind == RPAPI_MEDIA_M4A) {
            err = "FILE";
            for (int i = 0; i < 3 && err && !strcmp(err, "FILE") && wanted(p); i++)
                err = open_m4a(p);
            if (!err)
                src.rate = m4a_stream_rate(&src.tab);
        } else if (!err) {
            bool ok = false;
            for (int i = 0; i < 3 && !ok && wanted(p); i++)
                ok = probe(e.duration);
            if (!ok)
                err = "FILE";
        }
        if (err) {
            src_reset();
            if (wanted(p))
                link_event("RP ERR %u %s", p->gen, err);
            return;
        }
    }
    if (src.m4a) {
        /* « A » : flux AAC (ADTS), et non MP3 */
        link_event("RP INFO %u %" PRIu32 " %" PRIu32 " A", p->gen, m4a_stream_bytes(&src.tab), src.rate);
        play_m4a(p);
        return;
    }
    link_event("RP INFO %u %" PRIu32 " %" PRIu32, p->gen, src.total - src.head, src.rate);
    uint64_t skip = (uint64_t)p->sec * src.rate;
    uint32_t pos = skip < src.total - src.head ? src.head + (uint32_t)skip : src.total;
    int fails = 0;
    while (wanted(p) && pos < src.total) {
        if (!open_range(pos, 0)) {
            if (++fails > 6) {
                link_event("RP ERR %u FILE", p->gen);
                return;
            }
            ESP_LOGW(TAG, "reprise n° %d à l'octet %" PRIu32, fails, pos);
            wait_wanted(p, 500u << fails);
            continue;
        }
        /* Jusqu'à la fin du fichier, ou jusqu'à une coupure : après une longue pause, le serveur
         * a raccroché, et on rouvre au même endroit. La radio a une minute d'avance. */
        bool progress = false;
        for (int n; wanted(p) && (n = esp_http_client_read(http, (char *)buf, (int)size)) > 0;) {
            for (int off = 0; off < n;) {
                int w = wanted(p) ? chan_write(BL_CH_AUDIO, p->gen, buf + off, (size_t)(n - off)) : -1;
                if (w < 0)
                    break;
                off += w;
                if (!w)
                    vTaskDelay(pdMS_TO_TICKS(20));
            }
            pos += (uint32_t)n;
            progress = true;
        }
        esp_http_client_close(http);
        if (progress) {
            fails = 0;
        } else if (wanted(p)) {
            if (++fails > 6) {
                link_event("RP ERR %u FILE", p->gen);
                return;
            }
            wait_wanted(p, 500u << fails);
        }
    }
    if (wanted(p))
        chan_finish(BL_CH_AUDIO, p->gen);
}

/* ---------------------------------------------------------------- radio en ligne : écoute */

#define LIVE_TRIES 6             /* connexions de suite sans rien recevoir avant de renoncer */
#define TITLE_CHUNK 32           /* morceau de titre par message : « RP T+ 127 » et 32 octets font 42 sur 47 */

/* Ce que le serveur dit du flux dans ses en-têtes */
typedef struct {
    char type[48];
    uint32_t metaint, kbps;
} live_head_t;

static esp_err_t on_live(esp_http_client_event_t *ev)
{
    live_head_t *h = ev->user_data;
    if (ev->event_id != HTTP_EVENT_ON_HEADER || !h)
        return ESP_OK;
    if (!strcasecmp(ev->header_key, "Content-Type"))
        strlcpy(h->type, ev->header_value, sizeof h->type);
    else if (!strcasecmp(ev->header_key, "icy-metaint"))
        h->metaint = (uint32_t)strtoul(ev->header_value, NULL, 10);
    else if (!strcasecmp(ev->header_key, "icy-br"))
        h->kbps = (uint32_t)strtoul(ev->header_value, NULL, 10);
    return ESP_OK;
}

/* Ouvre le flux, en suivant les redirections. Retourne le client ouvert, ou NULL : `*refused` dit
 * alors que le serveur a répondu que ce flux n'existe pas, il est inutile d'insister. */
static esp_http_client_handle_t live_open(const play_t *p, live_head_t *head, bool *refused)
{
    esp_http_client_config_t cfg = {
        .url = p->url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = on_live,
        .user_data = head,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .timeout_ms = 10000,
        .user_agent = WEB_AGENT,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c)
        return NULL;
    /* le titre en cours, glissé dans le flux par les serveurs qui le connaissent */
    esp_http_client_set_header(c, "Icy-MetaData", "1");
    for (int hop = 0; hop < 6 && wanted(p); hop++) {
        memset(head, 0, sizeof *head);
        if (esp_http_client_open(c, 0) != ESP_OK || esp_http_client_fetch_headers(c) < 0)
            break;
        int status = esp_http_client_get_status_code(c);
        if (status >= 301 && status <= 308 && status != 304) {
            esp_err_t e = esp_http_client_set_redirection(c);
            esp_http_client_close(c);
            if (e != ESP_OK)
                break;
            continue;
        }
        if (status == 200)
            return c;
        ESP_LOGW(TAG, "radio en ligne : statut %d", status);
        *refused = status >= 400 && status < 500;
        break;
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return NULL;
}

/* Dit à la radio le titre en cours, par morceaux : « RP T= », « RP T+ »…, puis « RP T. » et sa
 * longueur. File des messages pleine : ce titre est sauté, le suivant passera. */
static void live_title(const play_t *p, const char *title)
{
    size_t len = strlen(title), at = 0;
    if (!link_event_room((unsigned)(len / (TITLE_CHUNK - 4) + 3)))
        return;
    do {
        size_t k = len - at > TITLE_CHUNK ? TITLE_CHUNK : len - at;
        while (k && at + k < len && ((unsigned char)title[at + k] & 0xC0) == 0x80)
            k--;                         /* jamais de caractère coupé en deux */
        if (k > 1 && at + k < len && title[at + k - 1] == ' ')
            k--;                         /* une espace en fin de message se perdrait : elle ouvre le suivant */
        link_event("RP T%c %u %.*s", at ? '+' : '=', p->gen, (int)k, title + at);
        at += k ? k : 1;
    } while (at < len);
    link_event("RP T. %u %u", p->gen, (unsigned)len);
}

/* Écoute d'une radio en ligne : le flux est lu tant que la radio le veut. Il n'a ni taille ni fin ;
 * si le serveur raccroche (ou si la radio, en pause, a cessé de le prendre), on le rouvre : il
 * reprend au direct. */
static void play_live(const play_t *p, uint8_t *buf, size_t size)
{
    static wradio_icy_t icy;             /* hors de la pile */
    static live_head_t head;
    bool told = false;                   /* la radio connaît le genre du flux */
    int fails = 0;
    if (!store) {
        link_event("RP ERR %u MEM", p->gen);
        return;
    }
    net_result_t r = net_up(20000);
    if (r != NET_OK) {
        link_event("RP ERR %u %s", p->gen, net_error(r));
        return;
    }
    while (wanted(p)) {
        bool refused = false, progress = false;
        const char *err = NULL;
        /* à chaque reprise : si le Wi-Fi a renoncé pendant une coupure de la box, c'est ce qui le relance */
        esp_http_client_handle_t c = net_up(20000) == NET_OK ? live_open(p, &head, &refused) : NULL;
        if (c) {
            wradio_kind_t kind = wradio_kind_of_type(head.type);
            if (kind == WRADIO_LIST || kind == WRADIO_OTHER)
                err = "FORMAT";          /* liste de lecture, HLS, Ogg… : inutile d'en lire davantage */
            wradio_icy_init(&icy, head.metaint);
            /* le début du flux, pour en connaître le genre et le débit */
            size_t got = 0;
            int n = 0;
            while (!err && got < size && wanted(p) && (n = esp_http_client_read(c, (char *)buf + got, (int)(size - got))) > 0)
                got += wradio_icy_feed(&icy, buf + got, (size_t)n);
            if (!err && got && wanted(p)) {
                uint32_t rate = 0;
                wradio_kind_t seen = wradio_sniff(buf, got, &rate);
                if (seen != WRADIO_UNKNOWN)
                    kind = seen;         /* le serveur annonce parfois un type faux : le début fait foi */
                if (kind != WRADIO_MP3 && kind != WRADIO_AAC) {
                    err = "FORMAT";
                } else {
                    /* MP3 : le débit de la première trame ; AAC : celui qu'annonce le serveur, plus
                     * sûr que la mesure de quelques trames. 0 : la radio le mesurera elle-même. */
                    if (head.kbps && head.kbps < 2000 && (kind == WRADIO_AAC || !rate))
                        rate = head.kbps * 125u;
                    if (!told) {
                        ESP_LOGI(TAG, "radio en ligne : %s, %" PRIu32 " octets/s, titres %s", kind == WRADIO_AAC ? "AAC" : "MP3",
                                 rate, icy.metaint ? "oui" : "non");
                        link_event("RP INFO %u 0 %" PRIu32 "%s", p->gen, rate, kind == WRADIO_AAC ? " A" : "");
                        told = true;
                    }
                    progress = send_audio(p, buf, got);
                    while (progress && wanted(p) && (n = esp_http_client_read(c, (char *)buf, (int)size)) > 0) {
                        size_t a = wradio_icy_feed(&icy, buf, (size_t)n);
                        if (icy.changed) {
                            icy.changed = false;
                            live_title(p, icy.title);
                        }
                        if (a && !send_audio(p, buf, a))
                            break;
                    }
                }
            }
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
        }
        if (!wanted(p))
            return;
        if (err) {
            link_event("RP ERR %u %s", p->gen, err);
            return;
        }
        if (progress) {
            fails = 0;
            ESP_LOGW(TAG, "radio en ligne : flux coupé, on le rouvre");
        } else if (refused || ++fails > LIVE_TRIES) {
            link_event("RP ERR %u FILE", p->gen);
            return;
        }
        wait_wanted(p, progress ? 500u : 500u << fails);
    }
}

static void play_task(void *arg)
{
    const size_t size = 4096;
    uint8_t *buf = malloc(size);
    static play_t p;             /* hors de la pile : la demande porte l'adresse d'un flux */
    for (;;) {
        xQueueReceive(play_q, &p, portMAX_DELAY);
        if (!buf || !wanted(&p))
            continue;
        playing = true;
        if (p.live)
            play_live(&p, buf, size);
        else
            play(&p, buf, size);
        if (http)
            esp_http_client_close(http);
        last_use = xTaskGetTickCount();
        playing = false;
    }
}

/* ---------------------------------------------------------------- commandes */

/* Première commande : mémoire et tâches. Un poste qui n'utilise pas le replay n'y perd rien. */
static void start(void)
{
    if (started)
        return;
    started = true;
    /* chaque attente de l'API écrirait un avertissement */
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_ERROR);
    store_lock = xSemaphoreCreateMutex();
    job_q = xQueueCreate(1, sizeof(job_t));
    play_q = xQueueCreate(1, sizeof(play_t));
    uint8_t *a = ext_malloc(AUDIO_RING), *l = ext_malloc(LIST_RING);
    store = heap_caps_calloc(STORE, sizeof(entry_t), MALLOC_CAP_SPIRAM);
    if (!a || !l || !store) {
        ESP_LOGE(TAG, "mémoire externe absente : replay impossible");
        store = NULL;
    }
    if (!l)
        l = malloc(1024);        /* de quoi répondre « E MEM » */
    chan_init(BL_CH_AUDIO, a, AUDIO_RING);
    chan_init(BL_CH_LIST, l, store ? LIST_RING : 1024);
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = ext_malloc, .free_fn = free});
    /* Départ au hasard : les numéros d'avant un redémarrage du modem ne désignent plus rien */
    next_id = (esp_random() & 0x3FFFFF) * STORE + 1;
    last_use = xTaskGetTickCount();
    xTaskCreatePinnedToCore(list_task, "rp_list", 8192, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(play_task, "rp_play", 8192, NULL, 5, NULL, 1);
}

void replay_init(void)
{
    net_setup();
}

bool replay_command(const char *cmd)
{
    /* hors de la pile : la demande porte l'adresse d'une émission. Une seule tâche appelle ici. */
    static job_t j;
    static play_t p;
    /* adresse du flux du « RP WPLAY » qui suit, reçue par morceaux (« RP W= » puis « RP W+ ») */
    static char web_url_in[WRADIO_URL_MAX];
    memset(&j, 0, sizeof j);
    memset(&p, 0, sizeof p);
    unsigned gen, hours, len;
    if (strncmp(cmd, "RP ", 3))
        return false;
    if (!strncmp(cmd, "RP KEY ", 7)) {
        link_event(key_save(strcmp(cmd + 7, "-") ? cmd + 7 : "") ? "RP KEY OK" : "ERR RP KEY");
        return true;
    }
    if (!strncmp(cmd, "RP CAP ", 7)) {       /* ce que la radio sait lire : 1 = AAC */
        cap_pages = atoi(cmd + 7) & 1;
        return true;
    }
    if (!strcmp(cmd, "RP STAT")) {
        link_event("RP STAT cle=%d api=%" PRIu32 " ram=%u ext=%u", key_load(), api_calls,
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        return true;
    }
    if (!strcmp(cmd, "RP STOP") || !strcmp(cmd, "RP OFF")) {
        if (!started)
            return true;
        play_gen = 0;
        chan_close(BL_CH_AUDIO);
        if (!strcmp(cmd, "RP OFF")) {     /* veille : plus besoin du Wi-Fi */
            list_gen = 0;
            chan_close(BL_CH_LIST);
            hold_until = 0;
            if (!update_installing())     /* sauf pour un son en cours de dépôt : il va au bout */
                net_down();
        }
        return true;
    }
    start();
    if (!strncmp(cmd, "RP FQ ", 6)) {         /* mots de la recherche qui suit */
        strlcpy(find_query, cmd + 6, sizeof find_query);
        return true;
    }
    if (!strncmp(cmd, "RP U= ", 6)) {         /* adresse de l'émission du « RP SHOWU » qui suit */
        strlcpy(show_url_in, cmd + 6, sizeof show_url_in);
        return true;
    }
    if (!strncmp(cmd, "RP U+ ", 6)) {
        strlcat(show_url_in, cmd + 6, sizeof show_url_in);
        return true;
    }
    if (!strncmp(cmd, "RP W= ", 6)) {
        strlcpy(web_url_in, cmd + 6, sizeof web_url_in);
        return true;
    }
    if (!strncmp(cmd, "RP W+ ", 6)) {
        strlcat(web_url_in, cmd + 6, sizeof web_url_in);
        return true;
    }
    if (sscanf(cmd, "RP WPLAY %u %u", &len, &gen) == 2) {
        /* radio en ligne : le flux de l'adresse reçue à l'instant. Un morceau manquant : la radio
         * la redonne. L'adresse ne sert qu'une fois. */
        bool whole = len && len < sizeof p.url && strlen(web_url_in) == len;
        p.gen = (uint8_t)gen;
        p.live = true;
        if (whole)
            strlcpy(p.url, web_url_in, sizeof p.url);
        web_url_in[0] = 0;
        play_gen = p.gen;
        chan_open(BL_CH_AUDIO, p.gen);
        if (whole)
            xQueueOverwrite(play_q, &p);
        else
            link_event("RP ERR %u GONE", p.gen);
        return true;
    }
    if (sscanf(cmd, "RP WFIND %u", &gen) == 1) {
        /* stations de l'annuaire dont le nom contient les mots donnés par « RP FQ » */
        j.web = true;
        j.gen = (uint8_t)gen;
        strlcpy(j.url, find_query, sizeof j.url);
    } else if (sscanf(cmd, "RP WTOP %2s %u", j.station, &gen) == 2) {
        j.web = j.top = true;    /* les plus écoutées de ce pays */
        j.gen = (uint8_t)gen;
    } else if (sscanf(cmd, "RP FIND %31s %u", j.station, &gen) == 2) {
        j.find = true;
        j.gen = (uint8_t)gen;
    } else if (sscanf(cmd, "RP DAY %31s %" SCNd64 " %u %u", j.station, &j.start, &hours, &gen) == 4) {
        j.end = j.start + (int64_t)hours * 3600;
        j.gen = (uint8_t)gen;
    } else if (sscanf(cmd, "RP SHOW %" SCNu32 " %23s %u", &j.id, j.cursor, &gen) == 3) {
        j.show = true;
        j.gen = (uint8_t)gen;
        if (!strcmp(j.cursor, "-"))
            j.cursor[0] = 0;
    } else if (sscanf(cmd, "RP SHOWU %u %23s %u", &len, j.cursor, &gen) == 3) {
        j.show = j.by_url = true;
        j.gen = (uint8_t)gen;
        if (!strcmp(j.cursor, "-"))
            j.cursor[0] = 0;
        /* un morceau manquant : adresse vide, la liste répond « GONE » et la radio redemande.
         * L'adresse ne sert qu'une fois : celle d'une demande ne peut pas passer pour la suivante */
        if (strlen(show_url_in) == len)
            strlcpy(j.url, show_url_in, sizeof j.url);
        show_url_in[0] = 0;
    } else if (sscanf(cmd, "RP PLAY %" SCNu32 " %" SCNu32 " %u", &p.id, &p.sec, &gen) == 3) {
        p.gen = (uint8_t)gen;
        play_gen = p.gen;
        chan_open(BL_CH_AUDIO, p.gen);
        xQueueOverwrite(play_q, &p);
        return true;
    } else {
        return false;
    }
    list_gen = j.gen;
    chan_open(BL_CH_LIST, j.gen);
    xQueueOverwrite(job_q, &j);
    return true;
}

/* ---------------------------------------------------------------- pour la page web et le Wi-Fi */

bool replay_key_present(void)
{
    return key_load();
}

bool replay_key_set(const char *k)
{
    return key_save(k);
}

/* Une demande minime à l'Open API : la clé est-elle acceptée ? */
static void key_check_task(void *arg)
{
    static const char body[] = "{\"query\":\"{ brand(id: FRANCEINTER) { title } }\"}";
    esp_http_client_config_t cfg = {
        .url = API_URL,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
    };
    int status = 0;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_header(c, "x-token", api_key);
        esp_http_client_set_post_field(c, body, (int)strlen(body));
        if (esp_http_client_perform(c) == ESP_OK)
            status = esp_http_client_get_status_code(c);
        esp_http_client_cleanup(c);
    }
    if (status)
        api_calls++;
    ESP_LOGI(TAG, "clé de l'Open API : statut %d", status);
    if (key_state == KEY_CHECKING)       /* sinon elle a encore changé entre-temps */
        key_state = status == 200 ? KEY_ACCEPTED : status == 401 || status == 403 ? KEY_REFUSED : KEY_NO_ANSWER;
    vTaskDelete(NULL);
}

void replay_key_check(void)
{
    if (!key_load() || key_state == KEY_CHECKING)
        return;
    key_state = KEY_CHECKING;
    if (xTaskCreatePinnedToCore(key_check_task, "rp_cle", 8192, NULL, 4, NULL, 1) != pdPASS)
        key_state = KEY_NO_ANSWER;
}

const char *replay_key_text(void)
{
    if (!key_load())
        return "absente";
    switch (key_state) {
    case KEY_CHECKING: return "enregistrée, vérification en cours";
    case KEY_ACCEPTED: return "enregistrée, acceptée par Radio France";
    case KEY_REFUSED: return "enregistrée, mais refusée par Radio France";
    case KEY_NO_ANSWER: return "enregistrée, non vérifiée (Radio France injoignable)";
    default: return "enregistrée";
    }
}

void replay_net_watch(void)
{
    start();
    last_use = xTaskGetTickCount();
}

void replay_net_used(void)
{
    last_use = xTaskGetTickCount();
}

uint32_t replay_net_hold_left(void)
{
    TickType_t hold = hold_until;
    int32_t left = (int32_t)(hold - xTaskGetTickCount());
    return hold && left > 0 ? (uint32_t)pdTICKS_TO_MS((TickType_t)left) : 0;
}

void replay_net_hold(uint32_t ms)
{
    TickType_t t = xTaskGetTickCount() + pdMS_TO_TICKS(ms);
    hold_until = t ? t : 1;
    last_use = xTaskGetTickCount();
}
