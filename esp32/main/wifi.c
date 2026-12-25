#include "wifi.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "link.h"
#include "net.h"
#include "replay.h"
#include "update.h"
#include "wcfg.h"

static const char *TAG = "wifi";

#define SCAN_MAX 16              /* réseaux annoncés à la radio */
#define JOIN_MS 30000
#define WEB_HOLD_MS 900000       /* page de configuration demandée : Wi-Fi gardé un quart d'heure */

enum { JOB_SCAN = 1, JOB_JOIN, JOB_WEB };
static QueueHandle_t jobs;
static wcfg_t cfg;

/* Une série d'événements ne doit pas déborder la file : la radio en prend un par échange */
static void wait_room(void)
{
    for (int i = 0; i < 150 && !link_event_room(4); i++)
        vTaskDelay(pdMS_TO_TICKS(20));
}

static void announce_config(void)
{
    char ssid[33], pass[65];
    if (net_creds_load(ssid, sizeof ssid, pass, sizeof pass))
        link_event("WCFG 1 %s", ssid);
    else
        link_event("WCFG 0");
}

static void wifi_task(void *arg)
{
    uint8_t job;
    for (;;) {
        xQueueReceive(jobs, &job, portMAX_DELAY);
        if (job == JOB_SCAN) {
            net_ap_t *ap = calloc(SCAN_MAX, sizeof *ap);
            int n = ap ? net_scan(ap, SCAN_MAX) : -1;
            ESP_LOGI(TAG, "recherche de réseaux : %d trouvés", n);
            for (int i = 0; i < n; i++) {
                wait_room();
                link_event("WFOUND %d %d %s", ap[i].rssi, ap[i].secure, ap[i].ssid);
            }
            wait_room();
            if (n < 0)
                link_event("WSCAN ERR");
            else
                link_event("WSCAN END %d", n);
            free(ap);
        } else if (job == JOB_WEB) {
            /* Page de configuration : Wi-Fi allumé s'il ne l'est pas, sans toucher à une connexion en
             * place (une écoute en cours continue), puis le serveur. Tant que le réseau n'est pas
             * rejoint, pas de serveur : la radio redemande chaque minute. */
            replay_net_hold(WEB_HOLD_MS);
            bool up = net_updating() ? net_ip()[0] != 0 : net_up(JOIN_MS) == NET_OK;
            bool ok = (up || update_web_on()) && update_web_start();
            wait_room();
            link_event("WEB %d", ok);
            if (up && net_ip()[0])
                link_event("%s STA %s", net_updating() ? "UPDATE" : "NET", net_ip());
            replay_net_hold(WEB_HOLD_MS);
        } else {
            net_result_t r = net_join(JOIN_MS);
            wait_room();
            if (r == NET_OK)
                link_event("WJOIN OK %s", net_ip());
            else
                link_event("WJOIN FAIL %s", r == NET_NO_CREDS ? "AUCUN" : r == NET_ERROR ? "AUTRE" : net_fail_cause());
        }
        /* Le Wi-Fi allumé pour cela s'éteindra comme après une écoute */
        if (!net_updating())
            replay_net_used();
    }
}

/* La tâche n'existe qu'à partir de la première demande */
static void post(uint8_t job)
{
    if (!net_updating())
        replay_net_watch();      /* c'est le replay qui éteint le Wi-Fi resté sans usage */
    if (!jobs) {
        jobs = xQueueCreate(2, sizeof job);
        if (!jobs || xTaskCreatePinnedToCore(wifi_task, "wifi_cfg", 4096, NULL, 4, NULL, 1) != pdPASS) {
            if (jobs)
                vQueueDelete(jobs);
            jobs = NULL;             /* nouvel essai à la demande suivante */
            link_event(job == JOB_SCAN ? "WSCAN ERR" : job == JOB_WEB ? "WEB 0" : "WJOIN FAIL AUTRE");
            return;
        }
    }
    if (xQueueSend(jobs, &job, 0) != pdTRUE)
        link_event(job == JOB_SCAN ? "WSCAN ERR" : job == JOB_WEB ? "WEB 0" : "WJOIN FAIL AUTRE");
}

bool wifi_command(const char *cmd)
{
    const char *why;
    if (!strcmp(cmd, "WSTAT")) {
        announce_config();
        link_event("WKEY %d", replay_key_present());
        link_event("WEB %d", update_web_on());      /* ce module sait servir sa page hors mode mise à jour */
        if (net_ip()[0])
            link_event("%s STA %s", net_updating() ? "UPDATE" : "NET", net_ip());
        else if (!net_radio_on())
            link_event("NET OFF");
        return true;
    }
    if (!strcmp(cmd, "WSCAN")) {
        post(JOB_SCAN);
        return true;
    }
    if (!strcmp(cmd, "WJOIN")) {
        post(JOB_JOIN);
        return true;
    }
    if (!strcmp(cmd, "WEB ON")) {
        post(JOB_WEB);
        return true;
    }
    switch (wcfg_command(&cfg, cmd, &why)) {
    case WCFG_NOT_MINE:
        return false;
    case WCFG_MORE:
        break;
    case WCFG_BAD:
        link_event("WSET ERR %s", why);
        break;
    case WCFG_FORGET:
        net_forget();
        link_event("WSET OK");
        link_event("WCFG 0");
        if (net_updating())
            link_event("UPDATE NOWIFI");
        break;
    case WCFG_SAVE:
        /* si la mémoire des réglages est en panne, le réseau sert quand même, jusqu'à la prochaine
         * coupure : de quoi ouvrir la page de mise à jour */
        net_creds_save(cfg.ssid, cfg.pass);
        link_event("WSET OK");
        link_event("WCFG 1 %s", cfg.ssid);
        post(JOB_JOIN);
        memset(&cfg, 0, sizeof cfg);     /* le mot de passe ne traîne pas dans ce tampon */
        break;
    }
    return true;
}
