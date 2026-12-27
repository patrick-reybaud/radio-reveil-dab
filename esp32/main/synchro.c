#include "synchro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bt.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"

#define ANSWER_MS 2500
static const char *TAG = "synchro";

typedef struct {
    int phase, mode, retard, poste, enceinte, mesure;
    int niv_poste, niv_enceinte;        /* 1 : cette radio ne les dit pas */
} etat_t;

/* La radio répond par la tâche des commandes (synchro_command) ; la page attend dans celle du serveur */
static SemaphoreHandle_t sem;
static etat_t etat;
static char err[12];
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

bool synchro_command(const char *cmd)
{
    etat_t e = {.niv_poste = 1, .niv_enceinte = 1};
    char why[sizeof err] = "";
    if (strncmp(cmd, "SYNC ", 5))
        return false;
    if (sscanf(cmd, "SYNC ETAT %d %d %d %d %d %d %d %d", &e.phase, &e.mode, &e.retard, &e.poste, &e.enceinte, &e.mesure,
               &e.niv_poste, &e.niv_enceinte) >= 6) {
        portENTER_CRITICAL(&mux);
        etat = e;
        portEXIT_CRITICAL(&mux);
    } else if (sscanf(cmd, "SYNC ERR %11s", why) == 1) {
        portENTER_CRITICAL(&mux);
        memcpy(err, why, sizeof err);
        portEXIT_CRITICAL(&mux);
    } else {
        return true;             /* message d'une radio plus récente : sans effet */
    }
    if (sem)
        xSemaphoreGive(sem);
    return true;
}

bool synchro_note(const char *body)
{
    if (strncmp(body, "BILAN ", 6))
        return false;
    char t[128];
    size_t n = 0;
    for (const char *p = body + 6; *p && n + 1 < sizeof t; p++)
        t[n++] = (unsigned char)*p < ' ' ? ' ' : *p;     /* une seule ligne au journal */
    t[n] = 0;
    ESP_LOGI(TAG, "mesure au micro : %s", t);
    return true;
}

bool synchro_demand(const char *body, char *msg, size_t size)
{
    int a, b, c, m, end = 0;
    if (!strcmp(body, "ETAT")) {
        snprintf(msg, size, "SYNC ?");
        return true;
    }
    if (sscanf(body, "BIPS %d%n", &a, &end) == 1 && end && !body[end] && a >= 0 && a <= SYNCHRO_CYCLES_MAX) {
        snprintf(msg, size, "SYNC BIPS %d", a);
        return true;
    }
    end = 0;
    if (sscanf(body, "BIPS %d %d %d%n", &a, &b, &c, &end) == 3 && end && !body[end] && a >= 1 && a <= SYNCHRO_CYCLES_MAX &&
        b >= SYNCHRO_NIVEAU_MIN && b <= 0 && c >= SYNCHRO_NIVEAU_MIN && c <= 0) {
        snprintf(msg, size, "SYNC BIPS %d %d %d", a, b, c);
        return true;
    }
    end = 0;
    if (sscanf(body, "ESSAI %d%n", &a, &end) == 1 && end && !body[end] && a >= 0 && a <= SYNCHRO_CYCLES_MAX) {
        snprintf(msg, size, "SYNC ESSAI %d", a);
        return true;
    }
    end = 0;
    if (sscanf(body, "MODE %d%n", &a, &end) == 1 && end && !body[end] && a >= 0 && a <= 3) {
        snprintf(msg, size, "SYNC MODE %d", a);
        return true;
    }
    end = 0;
    if (sscanf(body, "REGLE %d %d %d %d%n", &a, &b, &c, &m, &end) == 4 && end && !body[end] && a >= 0 && a <= SYNCHRO_RETARD_MAX &&
        b >= SYNCHRO_VOLUME_MIN && b <= 0 && c >= SYNCHRO_VOLUME_MIN && c <= 0 && (m == 0 || m == 1)) {
        snprintf(msg, size, "SYNC REGLE %d %d %d %d", a, b, c, m);
        return true;
    }
    return false;
}

/* Cet état est-il celui qui suit la demande ? La radio envoie aussi le sien d'elle-même, à chaque
 * changement : il peut arriver juste avant la réponse, et ne doit pas passer pour elle. */
static bool answers(const char *msg, const etat_t *e)
{
    int a, b, c, m;
    /* des bips qui en remplacent d'autres : un état d'avant, à d'autres niveaux, n'est pas la réponse (la radio
     * peut les baisser, jamais les monter) */
    if (sscanf(msg, "SYNC BIPS %d %d %d", &a, &b, &c) == 3)
        return e->phase == 2 && (e->niv_poste > 0 || (e->niv_poste <= b && e->niv_enceinte <= c));
    if (sscanf(msg, "SYNC BIPS %d", &a) == 1 || sscanf(msg, "SYNC ESSAI %d", &a) == 1)
        return (e->phase == 2) == (a > 0);
    if (sscanf(msg, "SYNC MODE %d", &a) == 1)
        return e->mode == a;
    if (sscanf(msg, "SYNC REGLE %d %d %d %d", &a, &b, &c, &m) == 4)     /* elle arrondit le retard à 5 ms */
        return abs(e->retard - a) < 5 && e->poste == b && e->enceinte == c && e->mesure == m;
    return true;
}

const char *synchro_ask(const char *msg, char *json, size_t size)
{
    etat_t e;
    char why[sizeof err];
    if (!sem)
        sem = xSemaphoreCreateBinary();
    if (!sem || !link_is_up())
        return "La radio n'est pas reliée au module.";
    xSemaphoreTake(sem, 0);
    portENTER_CRITICAL(&mux);
    err[0] = 0;
    portEXIT_CRITICAL(&mux);
    link_event("%s", msg);
    TickType_t t0 = xTaskGetTickCount(), max = pdMS_TO_TICKS(ANSWER_MS);
    bool heard = false;
    do {
        TickType_t el = xTaskGetTickCount() - t0;
        if (el >= max || !xSemaphoreTake(sem, max - el))
            return heard ? "Le poste n'a pas suivi cette demande : recommencez."
                         : "Le poste ne répond pas : il faut la version 0.18.2 de la radio, et qu'elle soit allumée.";
        heard = true;
        portENTER_CRITICAL(&mux);
        e = etat;
        memcpy(why, err, sizeof why);
        portEXIT_CRITICAL(&mux);
    } while (!why[0] && !answers(msg, &e));
    if (why[0])
        return !strcmp(why, "ENCEINTE") ? "Aucune enceinte n'est reliée au poste." :
               !strcmp(why, "REVEIL")   ? "Un réveil ou un minuteur sonne : arrêtez-le d'abord." :
               !strcmp(why, "VEILLE")   ? "Le poste est en veille : allumez-le, puis recommencez." :
               !strcmp(why, "SON")      ? "Ce que joue le poste n'est pas à 48 kHz : écoutez une autre station DAB+, puis recommencez." :
                                          "Le poste a refusé cette demande : il lui faut la version 0.18.2 de la radio.";
    snprintf(json, size, "{\"phase\":%d,\"mode\":%d,\"retard\":%d,\"poste\":%d,\"enceinte\":%d,\"mesure\":%s,\"propre\":%d,\"np\":%d,\"ne\":%d}", e.phase, e.mode,
             e.retard, e.poste, e.enceinte, e.mesure ? "true" : "false", bt_speaker_volume(), e.niv_poste, e.niv_enceinte);
    return NULL;
}
