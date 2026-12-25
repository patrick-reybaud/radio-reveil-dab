/* État du poste, rendu à la page de configuration du module (bt/jrnlink.h) : une clé, une valeur.
 * La page connaît ces clés et leur donne un libellé ; une clé qu'elle ne connaît pas s'affiche telle
 * quelle. Lu par la tâche de liaison : chaque valeur vient d'un instantané. */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "btctl.h"
#include "btlink.h"
#include "clock.h"
#include "fw_stage.h"
#include "journal.h"
#include "jrnlink.h"
#include "platform.h"
#include "power.h"
#include "radio.h"
#include "rpplayer.h"
#include "sons.h"
#include "task.h"

extern const fw_info_t fw_info;

bool etat_item(int i, char *key, size_t key_size, char *value, size_t value_size)
{
    const char *k = "";
    radio_status_t rs;
    btctl_status_t bt;
    value[0] = 0;
    switch (i) {
    case 0:
        k = "version";
        snprintf(value, value_size, "%s", platform_version_number());
        break;
    case 1:
        k = "compile";
        snprintf(value, value_size, "%.*s", (int)sizeof fw_info.built, fw_info.built);
        break;
    case 2: {
        k = "heure";
        struct tm tm;
        if (clock_is_set()) {
            clock_now(&tm);
            snprintf(value, value_size, "%04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec);
        } else {
            snprintf(value, value_size, "non réglée");
        }
        break;
    }
    case 3:
        k = "marche";
        snprintf(value, value_size, "%lu", (unsigned long)(platform_uptime_ms() / 1000u));
        break;
    case 4:
        k = "reset";
        snprintf(value, value_size, "%s", power_reset_text());
        break;
    case 5:
        k = "source";
        btctl_get(&bt);
        snprintf(value, value_size, "%s",
                 app_mode() == APP_STANDBY ? "veille" : app_mode() == APP_RINGING ? "réveil qui sonne"
                 : bt.phone && bt.phone_playing ? "Bluetooth" : replay_audio_active() ? "Wi-Fi" : "DAB+");
        break;
    case 6:
        k = "ecoute";
        radio_get_status(&rs);
        snprintf(value, value_size, "%.32s",
                 rs.state == RADIO_PLAYING ? rs.label : rs.state == RADIO_OFF ? "tuner au repos"
                 : rs.state == RADIO_STARTING ? "tuner en démarrage" : rs.state == RADIO_TUNING ? "accord en cours"
                 : rs.state == RADIO_NO_SIGNAL ? "pas de signal" : rs.state == RADIO_SCANNING ? "recherche des stations"
                 : "tuner absent ou muet");
        break;
    case 7:
        k = "volume";
        radio_get_status(&rs);
        snprintf(value, value_size, "%u", rs.volume);
        break;
    case 8:
        k = "tuner";
        radio_get_status(&rs);
        if (rs.state == RADIO_ERROR)
            snprintf(value, value_size, "absent ou muet");
        else if (rs.dongle_fw)
            snprintf(value, value_size, "présent (version %u)", rs.dongle_fw);
        else
            snprintf(value, value_size, "%s", rs.state == RADIO_OFF ? "au repos" : "présent");
        break;
    case 9:
        k = "telephone";
        btctl_get(&bt);
        snprintf(value, value_size, "%.30s", bt.phone ? bt.phone_name : "aucun");
        break;
    case 10:
        k = "enceinte";
        btctl_get(&bt);
        snprintf(value, value_size, "%.30s", bt.speaker != BTCTL_SPK_NONE ? bt.speaker_name : "aucune");
        break;
    case 11:
        k = "tas";
        snprintf(value, value_size, "%u", (unsigned)xPortGetFreeHeapSize());
        break;
    case 12:
        k = "tas_min";
        snprintf(value, value_size, "%u", (unsigned)xPortGetMinimumEverFreeHeapSize());
        break;
    case 13:
        k = "sons";
        snprintf(value, value_size, "%d/%d", sons_ready() ? sons_count() : 0, SONS_MAX);
        break;
    case 14:
        k = "liaison";
        btlink_stats_text(value, value_size);
        break;
    case 15: {
        k = "mem_ext";
        journal_stats_t js;
        journal_stats(&js);
        snprintf(value, value_size, "%s", js.flash ? "présente" : "ne répond pas");
        break;
    }
    case 16: {
        k = "traces";
        journal_stats_t js;
        journal_stats(&js);
        snprintf(value, value_size, "%lu lignes, %lu perdues", (unsigned long)js.lines,
                 (unsigned long)(js.dropped + js.limited));
        break;
    }
    default:
        return false;
    }
    snprintf(key, key_size, "%s", k);
    return true;
}
