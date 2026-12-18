#include "shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "audio_out.h"
#include "btlink.h"
#include "fwupdate.h"
#include "clock.h"
#include "cpuclk.h"
#include "display.h"
#include "log.h"
#include "platform.h"
#include "power.h"
#include "queue.h"
#include "radio.h"
#include "rpplayer.h"
#include "settings.h"
#include "stations.h"
#include "stm32h7xx_hal.h"
#include "task.h"
#include "ui.h"

#define LINE_MAX 80

static QueueHandle_t lines;

static void rx_task(void *arg)
{
    (void)arg;
    char line[LINE_MAX];
    size_t n = 0;
    for (;;) {
        int c = log_getc();
        if (c < 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (n) {
                line[n] = 0;
                xQueueSend(lines, line, 0);
                n = 0;
            }
        } else if (n < LINE_MAX - 1) {
            line[n++] = (char)c;
        }
    }
}

void shell_init(void)
{
    lines = xQueueCreate(4, LINE_MAX);
    xTaskCreate(rx_task, "shell", 512, NULL, 2, NULL);
}

static const char *state_name(radio_state_t s)
{
    static const char *names[] = {"arrêt", "démarrage", "accord", "lecture", "pas de signal", "scan", "erreur"};
    return s <= RADIO_ERROR ? names[s] : "?";
}

static void print_status(void)
{
    radio_status_t r;
    radio_get_status(&r);
    struct tm t;
    clock_now(&t);
    audio_out_stats_t a;
    audio_out_stats(&a);
    static const char *modes[] = {"radio", "veille", "sonnerie"};
    printf("%04d-%02d-%02d %02d:%02d:%02d%s  mode %s\n", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour,
           t.tm_min, t.tm_sec, clock_is_set() ? "" : " (non réglée)", modes[app_mode()]);
    printf("radio %s  %04X %s [%s %s]  %s  signal %u  vol %u%s\n", state_name(r.state), r.sid, r.label, r.ensemble,
           r.channel, r.format, r.signal, r.volume, r.muted ? " (muet)" : "");
    printf("AU %lu/%lu  RS corr %lu échec %lu  resync %lu  PCM %lu  sous-débits %lu  dérive %ld ppm\n",
           (unsigned long)r.au_ok, (unsigned long)r.au_bad, (unsigned long)r.rs_fixed, (unsigned long)r.rs_failed,
           (unsigned long)r.sync_lost, (unsigned long)audio_out_level(), (unsigned long)a.underruns, (long)a.ppm);
    printf("DLS « %s »  artiste « %s »  titre « %s »  images %lu\n", r.dls, r.artist, r.title,
           (unsigned long)r.slide_seq);
    printf("différé %s  retard %lu s  tampon %lu s  |  scan %u/%u trouvées %u  |  dongle fw %u %s  |  tas %u\n",
           r.paused ? "en pause" : "lecture", (unsigned long)r.delay_s, (unsigned long)r.buffer_s, r.scan_index,
           r.scan_total, r.scan_found, r.dongle_fw, r.dongle_id, (unsigned)xPortGetFreeHeapSize());
    const settings_t *s = settings_get();
    cpuclk_info_t ci;
    cpuclk_get(&ci, false);
    printf("égaliseur « %s »  graves %+d  aigus %+d  renfort à bas volume %s  limiteur %.1f dB  remises à zéro %lu  |  "
           "cœur %u MHz, charge %u %%  |  circuit Ethernet %s\n",
           eq_preset_name(s->eq_preset), s->eq_bass, s->eq_treble, s->eq_loudness ? "oui" : "non", (double)a.limiter_db,
           (unsigned long)a.eq_resets, ci.mhz, ci.load, platform_eth_state());
}

static void list_stations(void)
{
    for (int i = 0; i < stations_count(); i++) {
        const station_t *s = stations_get(i);
        printf("%3d. %-20s %04X  %3s  %3u kbit/s  sc %2u  %s\n", i + 1, s->label, s->sid, dab_channel_name(s->khz),
               s->bitrate, s->subch, s->ensemble);
    }
}

static uint16_t parse_station(const char *a)
{
    if (!a)
        return 0;
    char *end;
    long v = strtol(a, &end, 10);
    if (*end == 0 && v >= 1 && v <= stations_count())
        return stations_get((int)v - 1)->sid;
    return (uint16_t)strtol(a, NULL, 16);
}

static void exec(char *line)
{
    char *cmd = strtok(line, " ");
    char *a = strtok(NULL, " ");
    char *b = strtok(NULL, " ");
    if (!cmd)
        return;
    if (!strcmp(cmd, "help")) {
        printf("status | list | play <n|sid> | stop | scan [reset] | cancel | vol <0-100> | pause | resume | live\n"
               "seek <s> | key up|down|left|right|enter | wake [long] | screen <nom> | tone <n>|+<n>|off | ring <n>\n"
               "timer <s> | settime AAAA-MM-JJ HH:MM | bright <0-100> | tasks | lp on|off | sleep | audio on|off\n"
               "bt [status] | bt test <s> [diviseur] | bt speed <diviseur> | bt send <commande> | bt reset\n"
               "update [on|off|flash] | amp [on|off|auto] | cpu [auto|400|200]\n"
               "replay [status] | list | play <n> | seek <s> | pause | resume | stop | key <clé>\n");
    } else if (!strcmp(cmd, "status")) {
        print_status();
    } else if (!strcmp(cmd, "list")) {
        list_stations();
    } else if (!strcmp(cmd, "play")) {
        app_play_station(parse_station(a));
    } else if (!strcmp(cmd, "stop")) {
        app_standby();
    } else if (!strcmp(cmd, "scan")) {
        radio_scan_start(a && !strcmp(a, "reset"));
    } else if (!strcmp(cmd, "cancel")) {
        radio_scan_cancel();
    } else if (!strcmp(cmd, "vol") && a) {
        app_set_volume((uint8_t)atoi(a));
    } else if (!strcmp(cmd, "pause")) {
        radio_pause();
    } else if (!strcmp(cmd, "resume")) {
        radio_resume();
    } else if (!strcmp(cmd, "live")) {
        radio_go_live();
    } else if (!strcmp(cmd, "seek") && a) {
        radio_seek(atoi(a));
    } else if (!strcmp(cmd, "key") && a) {
        static const char *keys[] = {"up", "down", "left", "right", "enter"};
        for (int i = 0; i < 5; i++)
            if (!strcmp(a, keys[i])) {
                app_user_activity();
                ui_key(i);
            }
    } else if (!strcmp(cmd, "wake")) {
        app_user_activity();
        if (a && !strcmp(a, "long"))
            app_deep_off();
        else
            app_toggle();
    } else if (!strcmp(cmd, "screen") && a) {
        if (!ui_show_by_name(a))
            printf("écran inconnu\n");
    } else if (!strcmp(cmd, "tone") && a) {
        /* tone off | tone <n> (sonnerie seule) | tone +<n> (superposée 8 s) */
        if (!strcmp(a, "off"))
            radio_tone(false, 0), radio_overlay(0, 0, 0);
        else if (a[0] == '+')
            radio_overlay((uint8_t)atoi(a + 1), 8000, 60);
        else
            radio_tone(true, (uint8_t)atoi(a));
    } else if (!strcmp(cmd, "ring") && a) {
        app_ring_now(atoi(a));
    } else if (!strcmp(cmd, "settime") && a && b) {
        struct tm t = {0};
        if (sscanf(a, "%d-%d-%d", &t.tm_year, &t.tm_mon, &t.tm_mday) == 3 && sscanf(b, "%d:%d", &t.tm_hour, &t.tm_min) == 2) {
            t.tm_year -= 1900;
            t.tm_mon -= 1;
            clock_set_local(&t);
        }
    } else if (!strcmp(cmd, "bright") && a) {
        display_brightness((uint8_t)atoi(a));
    } else if (!strcmp(cmd, "lp") && a) {
        power_enable(!strcmp(a, "on"));
    } else if (!strcmp(cmd, "sleep")) {
        uint32_t why = power_sleep_once();
        printf("réveil : %lu\n", (unsigned long)why);
    } else if (!strcmp(cmd, "ulpm") && a) {
        extern bool display_use_ulpm;
        display_use_ulpm = !strcmp(a, "on");
    } else if (!strcmp(cmd, "wut")) {
        printf("cause : %lu\n", (unsigned long)power_test_wut());
    } else if (!strcmp(cmd, "audio") && a) {
        audio_out_power(!strcmp(a, "on"));
    } else if (!strcmp(cmd, "amp")) {
        /* amp : état ; amp on | off : forcé (essais du shield) ; amp auto : retour à la normale */
        if (a) {
            platform_amp_force(!strcmp(a, "on") ? 1 : !strcmp(a, "off") ? 0 : -1);
            platform_amp_poll();
        }
        printf("ampli : %s, commande D8 à %d%s\n", audio_out_amp_on() ? "alimenté" : "éteint",
               HAL_GPIO_ReadPin(GPIOJ, GPIO_PIN_5) == GPIO_PIN_SET,
               platform_amp_forced() >= 0 ? " (forcé par la console)" : "");
    } else if (!strcmp(cmd, "timer") && a) {
        app_timer_start((uint32_t)atoi(a));
    } else if (!strcmp(cmd, "deepoff") && a) {
        /* essai : arrêt profond avec réveil RTC dans a secondes */
        app_deep_off();
        power_set_alarm(clock_utc() + atoi(a));
    } else if (!strcmp(cmd, "rtc")) {
        int64_t u = clock_utc();
        printf("RTC utc=%ld (%02ld:%02ld:%02ld) TR=%08lx DR=%08lx SSR=%lu BDCR=%08lx\n", (long)u, (long)(u / 3600 % 24),
               (long)(u / 60 % 60), (long)(u % 60), (unsigned long)RTC->TR, (unsigned long)RTC->DR,
               (unsigned long)RTC->SSR, (unsigned long)RCC->BDCR);
    } else if (!strcmp(cmd, "cpu")) {
        /* cpu : vitesse et charge ; cpu 400 | 200 : vitesse imposée (essais) ; cpu auto : selon la charge */
        if (a)
            cpuclk_mode(!strcmp(a, "400") ? CPUGOV_FAST : !strcmp(a, "200") ? CPUGOV_SLOW : CPUGOV_AUTO);
        cpuclk_info_t ci;
        cpuclk_get(&ci, true);
        static const char *const modes_cpu[] = {"selon la charge", "400 MHz imposés", "200 MHz imposés",
                                                "200 MHz, essai du bruit de fond"};
        printf("cœur à %u MHz (%s), bus %lu MHz ; charge %u %%, maximum %u %% depuis la dernière lecture ; "
               "%u passage(s) à 400 MHz demandés par la charge\n",
               ci.mhz, modes_cpu[ci.mode], (unsigned long)(HAL_RCC_GetHCLKFreq() / 1000000), ci.load, ci.load_max, ci.boosts);
    } else if (!strcmp(cmd, "perf")) {
        extern volatile uint32_t perf_loop_max_ms, perf_lvgl_max_ms, perf_loops;
        printf("boucle UI : %lu tours, écart max %lu ms, rendu LVGL max %lu ms, rafraîchissements %lu\n",
               (unsigned long)perf_loops, (unsigned long)perf_loop_max_ms, (unsigned long)perf_lvgl_max_ms,
               (unsigned long)display_refresh_count());
        perf_loops = perf_loop_max_ms = perf_lvgl_max_ms = 0;
    } else if (!strcmp(cmd, "update")) {
        /* update on | off : mode mise à jour sans fil (Wi-Fi du modem) ; sans argument : état */
        if (a && !strcmp(a, "flash"))
            fwupdate_flash_test();
        else if (a)
            fwupdate_mode(!strcmp(a, "on"));
        char line[240];
        fwupdate_status(line, sizeof line);
        printf("mise à jour : mode %s%s%s, dernière réception : %s\n", fwupdate_key()[0] ? "lancé, clé " : "arrêté",
               fwupdate_key(), "", line);
    } else if (!strcmp(cmd, "bt")) {
        btlink_shell(a, b, strtok(NULL, ""));
    } else if (!strcmp(cmd, "replay")) {
        replay_shell(a, b, strtok(NULL, ""));
    } else if (!strcmp(cmd, "tasks")) {
        static char buf[1024];
        vTaskList(buf);
        printf("nom          état prio pile n°\n%s", buf);
    } else {
        printf("commande inconnue : %s (help)\n", cmd);
    }
}

void shell_poll(void)
{
    char line[LINE_MAX];
    while (xQueueReceive(lines, line, 0) == pdTRUE) {
        /* la clé de l'Open API ne s'affiche pas */
        printf("> %s\n", strncmp(line, "replay key ", 11) ? line : "replay key ...");
        exec(line);
    }
}
