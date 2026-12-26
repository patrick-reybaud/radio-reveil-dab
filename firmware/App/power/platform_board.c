/* Services plateforme (platform.h) pour la carte STM32H747I-DISCO */
#include "platform.h"

#include "FreeRTOS.h"
#include "app.h"
#include "audio_out.h"
#include "btctl.h"
#include "cpuclk.h"
#include "display.h"
#include "ethphy.h"
#include "journal.h"
#include "log.h"
#include "main.h"
#include "power.h"
#include "radio.h"
#include "task.h"

uint32_t platform_millis(void)
{
    return (uint32_t)xTaskGetTickCount();
}

uint32_t platform_uptime_ms(void)
{
    return (uint32_t)xTaskGetTickCount() + power_slept_ms();
}

void platform_backlight(uint8_t percent)
{
    static int last = -1;
    /* Veille écran éteint : la dalle dort. Un changement d'éclairage (passage du jour à la nuit)
     * la rallumerait à moitié ; il sera appliqué à son réveil, power.c fait alors oublier ce niveau. */
    if (power_screen_asleep()) {
        last = -1;
        return;
    }
    if (percent == last)
        return;
    last = percent;
    display_brightness(percent);
}

void platform_low_power(platform_lp_t level)
{
    power_request(level);
}

void platform_set_wakeup(int64_t utc)
{
    power_set_alarm(utc);
}

/* Registre de sauvegarde du RTC n° 1 (le n° 0 dit que l'heure est réglée, clock_rtc.c) : il survit à
 * tout redémarrage, pas à une coupure de courant. Secondes UTC sur 32 bits : suffisant jusqu'en 2106. */
extern RTC_HandleTypeDef hrtc;

int64_t platform_alarm_mark(void)
{
    return (int64_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR1);
}

void platform_set_alarm_mark(int64_t utc)
{
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR1, (uint32_t)utc);
}

const char *platform_version(void)
{
    return FW_VERSION " (" __DATE__ ")";
}

const char *platform_version_number(void)
{
    return FW_VERSION;
}

void platform_click(void)
{
    audio_out_click(app_click_volume());
}

void platform_cpu_info(uint16_t *mhz, uint8_t *load)
{
    cpuclk_info_t i;
    cpuclk_get(&i, false);
    /* la fréquence réelle du cœur : celle des bus ou le double, et les bus peuvent être à l'essai
     * (170 MHz donne 170 ou 340). `i.mhz` n'est que le nom de la vitesse, 200 ou 400. */
    *mhz = (uint16_t)(system_core_khz() / 1000u);
    *load = i.load;
}

const char *platform_eth_state(void)
{
    return ethphy_state();
}

/* Vitesse du cœur : pleine vitesse si l'utilisateur l'a demandé ; sinon selon la charge. Pendant la
 * recherche du bruit de fond, le toucher n'accélère plus (chaque geste donnerait 400 MHz pour une
 * minute et empêcherait de comparer les deux vitesses à l'oreille) ; la charge le peut toujours. */
static bool cpu_fast, noise_test;

static void cpu_apply(void)
{
    cpuclk_mode(cpu_fast ? CPUGOV_FAST : noise_test ? CPUGOV_QUIET : CPUGOV_AUTO);
}

void platform_cpu_fast(bool fast)
{
    cpu_fast = fast;
    cpu_apply();
}

uint32_t platform_bus_khz(void)
{
    return system_bus_khz();
}

uint32_t platform_bus_abandoned_khz(void)
{
    return system_bus_abandoned_khz();
}

void platform_bus_set(uint32_t khz)
{
    if (!system_bus_allowed(khz) || khz == system_bus_khz())
        return;
    LOG("main", "fréquence des bus : %lu,%lu MHz demandés, le poste redémarre", (unsigned long)(khz / 1000u),
        (unsigned long)(khz % 1000u / 100u));
    system_bus_request(khz);
    /* le récepteur est arrêté et son 5 V coupé avant le redémarrage, plutôt qu'en plein travail */
    radio_stop();
    journal_sync(800);
    NVIC_SystemReset();
}

/* Ampli du haut-parleur : allumé quand le poste doit se faire entendre, éteint en veille. « Radio
 * allumée » ne suffit pas : en veille, un réveil ou le minuteur qui sonnent, l'essai d'une sonnerie
 * dans les réglages et le téléphone qui joue doivent s'entendre aussi. Pendant le pré-démarrage
 * d'un réveil (radio lancée en sourdine 90 s avant), il reste éteint. Il l'est aussi, radio allumée,
 * quand le volume d'écoute est sous le seuil des réglages (app_speaker_wanted). */
static int8_t amp_forced = -1;      /* console : -1 automatique, 0 éteint, 1 allumé */

void platform_amp_force(int mode)
{
    amp_forced = (int8_t)mode;
}

int platform_amp_forced(void)
{
    return amp_forced;
}

/* Recherche du bruit de fond : ampli allumé, silence envoyé au haut-parleur */
void platform_noise_modem_off(bool off)
{
    power_modem_test(noise_test && off);
}

void platform_noise_test(bool on)
{
    noise_test = on;
    audio_out_silence(on);
    if (!on)
        power_modem_test(false);
    cpu_apply();
}

void platform_amp_poll(void)
{
    bool want;
    /* Un réveil ou le minuteur doivent s'entendre quoi qu'il arrive : ils mettent fin à l'essai */
    if (noise_test && (app_mode() == APP_RINGING || app_timer_ringing()))
        platform_noise_test(false);
    if (noise_test) {
        want = true;
    } else if (amp_forced >= 0) {
        want = amp_forced;
    } else {
        btctl_status_t bt;
        btctl_get(&bt);
        want = app_speaker_wanted(radio_tone_active(), bt.phone && bt.phone_playing);
    }
    audio_out_amp_poll(want);
}
