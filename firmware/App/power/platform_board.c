/* Services plateforme (platform.h) pour la carte STM32H747I-DISCO */
#include "platform.h"

#include "FreeRTOS.h"
#include "app.h"
#include "audio_out.h"
#include "btctl.h"
#include "display.h"
#include "main.h"
#include "power.h"
#include "radio.h"
#include "task.h"

uint32_t platform_millis(void)
{
    return (uint32_t)xTaskGetTickCount();
}

void platform_backlight(uint8_t percent)
{
    static int last = -1;
    if (percent == last)
        return;
    last = percent;
    display_brightness(percent);
}

void platform_low_power(bool deep)
{
    power_request(deep);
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

void platform_click(void)
{
    audio_out_click();
}

/* Ampli du haut-parleur : allumé quand le poste doit se faire entendre, éteint en veille. « Radio
 * allumée » ne suffit pas : en veille, un réveil ou le minuteur qui sonnent, l'essai d'une sonnerie
 * dans les réglages et le téléphone qui joue doivent s'entendre aussi. Pendant le pré-démarrage
 * d'un réveil (radio lancée en sourdine 90 s avant), il reste éteint. */
static int8_t amp_forced = -1;      /* console : -1 automatique, 0 éteint, 1 allumé */

void platform_amp_force(int mode)
{
    amp_forced = (int8_t)mode;
}

int platform_amp_forced(void)
{
    return amp_forced;
}

void platform_amp_poll(void)
{
    bool want;
    if (amp_forced >= 0) {
        want = amp_forced;
    } else {
        btctl_status_t bt;
        btctl_get(&bt);
        want = app_mode() != APP_STANDBY || app_timer_ringing() || radio_tone_active() ||
               (bt.phone && bt.phone_playing);
    }
    audio_out_amp_poll(want);
}
