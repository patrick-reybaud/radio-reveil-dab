#include "majnet.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "fw_stage.h"
#include "link.h"
#include "majfiche.h"
#include "net.h"
#include "replay.h"
#include "update.h"

static const char *TAG = "majnet";

/* Le dépôt est dans le micrologiciel, pas dans un réglage : c'est la signature qui protège, mais
 * rien ne doit pouvoir détourner le poste vers une autre adresse. (Redéfini par tests/majqemu.) */
#ifndef MAJ_BASE
#define MAJ_BASE "https://github.com/patrick-reybaud/radio-reveil-dab/releases/"
#endif
#ifndef MAJ_FICHE_URL
#define MAJ_FICHE_URL MAJ_BASE "latest/download/maj.txt"
#endif
#define HTTP_MS 15000
#define HOPS 6                   /* GitHub en fait deux : la dernière version, puis son stockage */
#define HEAD 4096                /* début du fichier de la radio lu par la preuve */

extern const unsigned char cle_start[] asm("_binary_maj_cle_pem_start");
extern const unsigned char cle_end[] asm("_binary_maj_cle_pem_end");

enum { JOB_CHECK = 1, JOB_MODULE, JOB_RADIO, JOB_PROVE, JOB_RUN };
typedef struct {
    uint8_t what;
    char have[MAJ_VERSION_MAX];  /* version de la radio en place */
    void (*fn)(void *arg);       /* JOB_RUN : travail d'un autre module (majnet_run) */
    void *arg;
} job_t;

static QueueHandle_t jobs;
static bool running;                     /* une demande est en cours : sous verrou, deux tâches en déposent */
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static bool take(void)
{
    portENTER_CRITICAL(&mux);
    bool ok = !running;
    running = true;
    portEXIT_CRITICAL(&mux);
    return ok;
}

static void release(void)
{
    portENTER_CRITICAL(&mux);
    running = false;
    portEXIT_CRITICAL(&mux);
}

/* ---------------------------------------------------------------- HTTPS */

typedef struct {
    esp_http_client_handle_t c;
    uint32_t done, total;
    int told;                    /* dernier pourcentage annoncé, -1 : ne rien annoncer */
    bool lost;                   /* la lecture s'est arrêtée avant la fin */
} dl_t;

/* Ouvre l'adresse en suivant les redirections. NULL si le fichier est prêt à être lu, sinon la cause. */
static const char *http_open(dl_t *d, const char *url)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "radio-reveil",
        .timeout_ms = HTTP_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 4096,          /* l'adresse finale de GitHub fait un millier de caractères */
        .disable_auto_redirect = true,
    };
    d->c = esp_http_client_init(&cfg);
    if (!d->c)
        return "NET";
    for (int hop = 0; hop < HOPS; hop++) {
        esp_err_t e = esp_http_client_open(d->c, 0);
        if (e != ESP_OK || esp_http_client_fetch_headers(d->c) < 0) {
            ESP_LOGW(TAG, "connexion impossible (%s)", esp_err_to_name(e));
            return "NET";
        }
        int status = esp_http_client_get_status_code(d->c);
        if (status == 200)
            return NULL;
        if (status < 301 || status > 308 || status == 304) {
            ESP_LOGW(TAG, "statut %d", status);
            return status == 404 ? "NONE" : "NET";
        }
        e = esp_http_client_set_redirection(d->c);
        esp_http_client_close(d->c);
        if (e != ESP_OK || esp_http_client_get_transport_type(d->c) != HTTP_TRANSPORT_OVER_SSL) {
            ESP_LOGW(TAG, "redirection refusée");
            return "NET";
        }
    }
    return "NET";
}

static void http_close(dl_t *d)
{
    if (d->c)
        esp_http_client_cleanup(d->c);
    d->c = NULL;
}

/* Lit exactement `want` octets : c'est par là que les fichiers arrivent dans update.c */
static bool dl_read(void *ctx, uint8_t *buf, size_t want)
{
    dl_t *d = ctx;
    for (size_t got = 0; got < want;) {
        int n = esp_http_client_read(d->c, (char *)buf + got, (int)(want - got));
        if (n <= 0) {
            d->lost = true;
            return false;
        }
        got += (size_t)n;
        d->done += (uint32_t)n;
    }
    if (d->told >= 0 && d->total) {
        int pct = (int)((uint64_t)d->done * 100u / d->total);
        if (pct >= d->told + 5 && link_event_room(4)) {
            d->told = pct - pct % 5;
            link_event("MAJ P %d", d->told);
        }
    }
    return true;
}

/* ---------------------------------------------------------------- fiche */

/* Lit la fiche publiée et vérifie sa signature. NULL si elle est bonne, sinon la cause. */
static const char *fiche_get(maj_fiche_t *f)
{
    dl_t d = {.told = -1};
    char *text = malloc(MAJ_FICHE_MAX + 1);
    const char *err = text ? http_open(&d, MAJ_FICHE_URL) : "NET";
    size_t len = 0;
    while (!err && len <= MAJ_FICHE_MAX) {
        int n = esp_http_client_read(d.c, text + len, (int)(MAJ_FICHE_MAX + 1 - len));
        if (n < 0)
            err = "NET";
        if (n <= 0)
            break;
        len += (size_t)n;
    }
    if (!err && !esp_http_client_is_complete_data_received(d.c))
        err = len > MAJ_FICHE_MAX ? "FICHE" : "NET";
    http_close(&d);
    if (!err && !maj_fiche_read(text, len, f))
        err = "FICHE";
    if (!err && !maj_fiche_signed(text, f, cle_start, (size_t)(cle_end - cle_start)))
        err = "SIGN";
    free(text);
    if (err)
        ESP_LOGW(TAG, "fiche de la dernière version : %s", err);
    else
        ESP_LOGI(TAG, "dernière version publiée (%s) : radio %s, module %s", f->tag, f->radio.version, f->module.version);
    return err;
}

static const char *file_open(dl_t *d, const maj_fiche_t *f, const char *name)
{
    char url[160];
    snprintf(url, sizeof url, MAJ_BASE "download/%s/%s", f->tag, name);
    const char *err = http_open(d, url);
    return err && !strcmp(err, "NONE") ? "FILE" : err;
}

/* ---------------------------------------------------------------- demandes */

static const char *net_ready(void)
{
    if (net_updating())
        return net_ip()[0] ? NULL : "WIFI";
    net_result_t r = net_up(25000);
    return r == NET_OK ? NULL : r == NET_NO_CREDS ? "NOWIFI" : "WIFI";
}

static void note_send(const char *note)
{
    const size_t part = 36;              /* « MAJ N+ » et 36 octets : loin des 47 d'un message */
    for (size_t at = 0, len = strlen(note); at < len;) {
        size_t n = len - at < part ? len - at : part;
        while (n && at + n < len && ((unsigned char)note[at + n] & 0xC0) == 0x80)
            n--;
        link_event("MAJ N%c %.*s", at ? '+' : '=', (int)n, note + at);
        at += n;
    }
}

static const char *check(maj_fiche_t *f)
{
    const char *err = fiche_get(f);
    if (err)
        return err;
    for (int i = 0; i < 100 && !link_event_room(8); i++)
        vTaskDelay(pdMS_TO_TICKS(50));
    link_event("MAJ R %s %" PRIu32, f->radio.version, f->radio.size);
    link_event("MAJ M %s %" PRIu32, f->module.version, f->module.size);
    note_send(f->note);
    link_event("MAJ OK");
    return NULL;
}

static const char *get_module(maj_fiche_t *f)
{
    const char *err = fiche_get(f);
    if (err)
        return err;
    if (!maj_version_newer(f->module.version, esp_app_get_description()->version))
        return "OLD";
    dl_t d = {.total = f->module.size};
    err = file_open(&d, f, "bt_modem.bin");
    if (!err) {
        link_event("MAJ P 0");
        const char *why = update_install_module(dl_read, &d, f->module.size, f->module.sha256, f->module.version);
        if (why) {
            ESP_LOGW(TAG, "module : %s", why);
            err = d.lost ? "NET" : "FILE";
        }
    }
    http_close(&d);
    if (!err) {
        link_event("MAJ DONE M");
        update_restart();
    }
    return err;
}

static const char *get_radio(maj_fiche_t *f, const char *have)
{
    const char *err = fiche_get(f);
    if (err)
        return err;
    if (!maj_version_newer(f->radio.version, have))
        return "OLD";
    /* La radio prépare sa flash avant que le fichier arrive, plusieurs secondes : la connexion est
     * donc ouverte d'abord, et c'est elle qui attend */
    dl_t d = {.total = f->radio.size, .told = -1};
    err = file_open(&d, f, "radio_reveil.bin");
    if (!err) {
        const char *why = update_install_radio(dl_read, &d, f->radio.size, f->radio.sha256, f->radio.version);
        if (why) {
            ESP_LOGW(TAG, "radio : %s", why);
            err = d.lost ? "NET" : "RADIO";
        }
    }
    http_close(&d);
    return err;
}

static const char *prove(maj_fiche_t *f)
{
    const char *err = fiche_get(f);
    if (err)
        return err;
    dl_t d = {.told = -1};
    uint8_t *head = malloc(HEAD);
    err = head ? file_open(&d, f, "radio_reveil.bin") : "NET";
    if (!err && !dl_read(&d, head, HEAD))
        err = "NET";
    if (!err) {
        const fw_info_t *i = (const fw_info_t *)(head + FW_INFO_OFFSET);
        if (!fw_image_plausible(head) || strncmp(i->version, f->radio.version, sizeof i->version))
            err = "FILE";
    }
    http_close(&d);
    free(head);
    if (!err)
        update_proved();
    return err;
}

static void maj_task(void *arg)
{
    static maj_fiche_t f;                /* hors de la pile ; une seule tâche */
    job_t j;
    for (;;) {
        xQueueReceive(jobs, &j, portMAX_DELAY);
        if (j.what == JOB_RUN) {         /* il s'occupe lui-même du réseau et de ses réponses */
            j.fn(j.arg);
            release();
            continue;
        }
        const char *err = net_ready();
        if (!err)
            err = j.what == JOB_CHECK ? check(&f) : j.what == JOB_MODULE ? get_module(&f)
                  : j.what == JOB_RADIO ? get_radio(&f, j.have) : prove(&f);
        if (!net_updating())
            replay_net_used();           /* le Wi-Fi s'éteindra comme après une écoute */
        release();
        if (err && j.what != JOB_PROVE)
            link_event("MAJ ERR %s", err);
        else if (err)
            ESP_LOGW(TAG, "preuve par GitHub : %s", err);
    }
}

/* Dépose une demande. La tâche n'existe qu'à partir de la première. */
static bool post(const job_t *j)
{
    if (!take())
        return false;
    if (!jobs) {
        jobs = xQueueCreate(1, sizeof *j);
        if (!jobs || xTaskCreatePinnedToCore(maj_task, "maj", 8192, NULL, 4, NULL, 1) != pdPASS) {
            if (jobs)
                vQueueDelete(jobs);
            jobs = NULL;
            release();
            return false;
        }
    }
    if (xQueueSend(jobs, j, 0) != pdTRUE) {
        release();
        return false;
    }
    return true;
}

bool majnet_command(const char *cmd)
{
    job_t j = {0};
    if (strncmp(cmd, "MAJ ", 4))
        return false;
    if (!strcmp(cmd, "MAJ CHECK")) {
        j.what = JOB_CHECK;
        if (!net_updating())
            replay_net_watch();          /* c'est le replay qui éteint le Wi-Fi resté sans usage */
    } else if (!strcmp(cmd, "MAJ GET M")) {
        j.what = JOB_MODULE;
    } else if (!strncmp(cmd, "MAJ GET R ", 10) && strlen(cmd + 10) < sizeof j.have && maj_version(cmd + 10)) {
        j.what = JOB_RADIO;
        strcpy(j.have, cmd + 10);
    } else {
        link_event("MAJ ERR CMD");
        return true;
    }
    if (j.what != JOB_CHECK && !update_mode_on())
        link_event("MAJ ERR MODE");
    else if (!post(&j))
        link_event("MAJ ERR BUSY");
    return true;
}

void majnet_prove(void)
{
    post(&(job_t){.what = JOB_PROVE});
}

bool majnet_run(void (*fn)(void *arg), void *arg)
{
    return post(&(job_t){.what = JOB_RUN, .fn = fn, .arg = arg});
}
