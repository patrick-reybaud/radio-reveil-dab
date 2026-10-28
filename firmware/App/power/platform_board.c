/* Services plateforme (platform.h) pour la carte STM32H747I-DISCO */
#include "platform.h"

#include "FreeRTOS.h"
#include "audio_out.h"
#include "display.h"
#include "main.h"
#include "power.h"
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

const char *platform_version(void)
{
    return FW_VERSION " (" __DATE__ ")";
}

void platform_click(void)
{
    audio_out_click();
}
