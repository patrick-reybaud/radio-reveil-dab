/* Horloge de la carte : RTC sur LSE 32,768 kHz, en UTC. Le domaine de sauvegarde conserve
 * l'heure à travers les resets (pas de pile sur la Discovery : elle est perdue hors tension).
 * Le registre de sauvegarde 0 indique que l'heure a été réglée. */
#include <string.h>

#include "clock.h"
#include "log.h"
#include "stm32h7xx_hal.h"

#define BKP_MAGIC 0x52544331u   /* « RTC1 » */

RTC_HandleTypeDef hrtc;
static int64_t last_dab_sync;

/* Jours depuis 1970-01-01 pour une date du calendrier grégorien (H. Hinnant) */
static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

void clock_rtc_init(void)
{
    RCC_PeriphCLKInitTypeDef clk = {0};
    HAL_PWR_EnableBkUpAccess();
    clk.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    clk.RTCClockSelection = RCC_RTCCLKSOURCE_LSE;
    HAL_RCCEx_PeriphCLKConfig(&clk);
    __HAL_RCC_RTC_ENABLE();
    __HAL_RCC_RTC_CLK_ENABLE();

    hrtc.Instance = RTC;
    hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
    hrtc.Init.AsynchPrediv = 127;
    hrtc.Init.SynchPrediv = 255;
    hrtc.Init.OutPut = RTC_OUTPUT_DISABLE;
    hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hrtc.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;
    hrtc.Init.OutPutRemap = RTC_OUTPUT_REMAP_NONE;
    /* HAL_RTC_Init ne touche pas au calendrier s'il est déjà initialisé (INITS) */
    HAL_RTC_Init(&hrtc);
    /* Lecture directe des compteurs : après un mode Stop, les registres « ombre » gardent
     * l'heure d'avant le sommeil tant qu'ils ne sont pas resynchronisés (l'heure retardait
     * de la durée de la veille). */
    HAL_RTCEx_EnableBypassShadow(&hrtc);
    if (clock_is_set()) {
        LOG("clock", "heure conservée depuis le dernier démarrage");
    } else {
        LOG("clock", "heure inconnue (en attente du DAB ou d'un réglage manuel)");
    }
}

bool clock_is_set(void)
{
    return HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR0) == BKP_MAGIC;
}

int64_t clock_utc(void)
{
    /* Compteurs lus sans registres ombre : on relit tant qu'un changement de seconde ou de
     * jour tombe entre la lecture de l'heure et celle de la date */
    uint32_t tr, dr;
    do {
        tr = RTC->TR;
        dr = RTC->DR;
    } while (tr != RTC->TR || dr != RTC->DR);
#define BCD(v) ((((v) >> 4) & 0xF) * 10 + ((v) & 0xF))
    unsigned hh = BCD((tr >> 16) & 0x3F), mi = BCD((tr >> 8) & 0x7F), ss = BCD(tr & 0x7F);
    unsigned yy = BCD((dr >> 16) & 0xFF), mo = BCD((dr >> 8) & 0x1F), dd = BCD(dr & 0x3F);
#undef BCD
    int64_t days = days_from_civil(2000 + (int)yy, mo, dd);
    return days * 86400 + hh * 3600 + mi * 60 + ss;
}

void clock_set_utc(int64_t utc, uint16_t ms, bool from_dab)
{
    (void)ms;
    int y;
    unsigned m, d;
    int64_t days = utc >= 0 ? utc / 86400 : (utc - 86399) / 86400;
    int64_t sec = utc - days * 86400;
    civil_from_days(days, &y, &m, &d);
    if (y < 2000 || y > 2099)
        return;

    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef dt = {0};
    t.Hours = (uint8_t)(sec / 3600);
    t.Minutes = (uint8_t)(sec / 60 % 60);
    t.Seconds = (uint8_t)(sec % 60);
    t.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    t.StoreOperation = RTC_STOREOPERATION_RESET;
    dt.Year = (uint8_t)(y - 2000);
    dt.Month = (uint8_t)m;
    dt.Date = (uint8_t)d;
    dt.WeekDay = (uint8_t)((days + 3) % 7 + 1);   /* 1970-01-01 était un jeudi ; 1 = lundi */
    HAL_RTC_SetTime(&hrtc, &t, RTC_FORMAT_BIN);
    HAL_RTC_SetDate(&hrtc, &dt, RTC_FORMAT_BIN);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, BKP_MAGIC);
    if (from_dab)
        last_dab_sync = utc;
}

int64_t clock_last_dab_sync(void)
{
    return last_dab_sync;
}
