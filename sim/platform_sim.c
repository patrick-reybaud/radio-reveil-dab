/* Services plateforme simulés : temps monotone, éclairage (assombrit la fenêtre), journal. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "app.h"
#include "clock.h"
#include "platform.h"
#include "sim.h"

static uint8_t backlight = 100;

uint32_t platform_millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

uint32_t platform_uptime_ms(void)
{
    return platform_millis();
}

void platform_backlight(uint8_t percent)
{
    if (percent != backlight && sim_verbose)
        printf("[plateforme] éclairage %u %%\n", percent);
    backlight = percent;
}

uint8_t sim_backlight(void)
{
    return backlight;
}

void platform_low_power(platform_lp_t level)
{
    static const char *const names[] = {"heure affichée", "écran éteint, le toucher montre l'heure",
                                        "écran éteint, bouton seul", "arrêt complet"};
    if (sim_verbose)
        printf("[plateforme] basse consommation demandée : %s\n", names[level]);
}

void platform_set_wakeup(int64_t utc)
{
    if (!sim_verbose)
        return;
    if (!utc) {
        printf("[plateforme] réveil RTC : aucun\n");
        return;
    }
    struct tm t;
    clock_local(utc, &t);
    printf("[plateforme] réveil RTC programmé le %02d/%02d à %02d:%02d:%02d\n",
           t.tm_mday, t.tm_mon + 1, t.tm_hour, t.tm_min, t.tm_sec);
}

static int64_t alarm_mark;
int64_t platform_alarm_mark(void) { return alarm_mark; }
void platform_set_alarm_mark(int64_t utc) { alarm_mark = utc; }

const char *platform_version(void)
{
    return SIM_FW_VERSION " (" __DATE__ ")";
}

const char *platform_version_number(void)
{
    return SIM_FW_VERSION;
}

unsigned sim_clicks;

void platform_click(void)
{
    if (!app_click_volume())
        return;             /* comme sur la carte : pas de son de touche à volume zéro */
    sim_clicks++;
    if (sim_verbose)
        printf("[ui] clic\n");
}

void platform_noise_test(bool on)
{
    if (sim_verbose)
        printf("[plateforme] recherche du bruit de fond : %s\n", on ? "ampli allumé, silence" : "terminée");
}

void platform_noise_modem_off(bool off)
{
    if (sim_verbose)
        printf("[plateforme] module Bluetooth et Wi-Fi : %s\n", off ? "éteint pour l'essai" : "rallumé");
}

const char *platform_eth_state(void)
{
    return "éteint";
}

static bool cpu_fast;
static uint32_t bus_khz = 200000;

uint32_t platform_bus_khz(void)
{
    /* SIM_BUS=162500 : comme si ce réglage d'essai était en service */
    static bool read;
    if (!read) {
        read = true;
        const char *e = getenv("SIM_BUS");
        if (e && atol(e) > 0)
            bus_khz = (uint32_t)atol(e);
    }
    return bus_khz;
}

uint32_t platform_bus_abandoned_khz(void)
{
    return 0;
}

void platform_bus_set(uint32_t khz)
{
    bus_khz = khz;      /* la carte redémarre ; ici le réglage est pris tout de suite */
    if (sim_verbose)
        printf("[plateforme] bus du processeur : %lu kHz\n", (unsigned long)khz);
}

void platform_cpu_info(uint16_t *mhz, uint8_t *load)
{
    *mhz = (uint16_t)(platform_bus_khz() * (cpu_fast ? 2u : 1u) / 1000u);
    *load = cpu_fast ? 17 : 34;
}

void platform_cpu_fast(bool fast)
{
    cpu_fast = fast;
    if (sim_verbose)
        printf("[plateforme] processeur : %s\n", fast ? "400 MHz" : "200 MHz tant que la charge le permet");
}
