/* Services plateforme simulés : temps monotone, éclairage (assombrit la fenêtre), journal. */
#include <stdio.h>
#include <time.h>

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

void platform_low_power(bool deep)
{
    if (sim_verbose)
        printf("[plateforme] basse consommation demandée : %s\n", deep ? "Standby (écran éteint)" : "Stop (heure affichée)");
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
    return "simulateur " __DATE__;
}

void platform_click(void)
{
    if (sim_verbose)
        printf("[ui] clic\n");
}
