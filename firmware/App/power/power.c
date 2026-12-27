#include "power.h"

#include <stdio.h>

#include "FreeRTOS.h"
#include "app.h"
#include "audio_out.h"
#include "btctl.h"
#include "btlink.h"
#include "bugctl.h"
#include "clock.h"
#include "cpuclk.h"
#include "display.h"
#include "fwupdate.h"
#include "i2c_bus.h"
#include "journal.h"
#include "log.h"
#include "main.h"
#include "majauto.h"
#include "platform.h"
#include "radio.h"
#include "sons.h"
#include "stm32h747i_discovery_sdram.h"
#include "task.h"
#include "telctl.h"
#include "input.h"
#include "lvgl.h"

/* Laisser le débogueur connecté en Stop/Standby (consomme davantage : à 0 pour mesurer) */
#ifndef POWER_DEBUG
#define POWER_DEBUG 1
#endif

#define WAKE_PERIOD_S 15
/* Arrêt complet : on n'y entre pas, ou on en sort, quand un réveil est à moins de cela. L'alarme RTC
 * tombe 90 s avant l'heure, mais ne réveille la carte que si elle la trouve en Stop. */
#define ALARM_GUARD_S (90 + WAKE_PERIOD_S + 5)

enum { WAKE_RTC = 1, WAKE_ALARM = 2, WAKE_USER = 4, WAKE_BUTTON = 8 };
/* Demande en attente : le niveau voulu (platform_lp_t) + 1, 0 = aucune */
enum { REQ_NONE, REQ_CLOCK, REQ_DARK_TOUCH, REQ_DARK, REQ_OFF };
#define PEEK_MS 6000            /* écran éteint, un toucher : l'heure reste affichée ce temps-là */
#define LONG_PRESS_MS 3000      /* bouton tenu : arrêt complet (même durée que input.c) */

extern RTC_HandleTypeDef hrtc;
static IWDG_HandleTypeDef hiwdg;
static volatile uint32_t wake_reason;
static volatile uint8_t request;     /* REQ_… */
static bool peeking;                 /* écran éteint, un toucher vient de montrer l'heure */
static bool fading;                  /* l'éclairage descend avant que la dalle dorme (fade_dark) */
static TickType_t fade_since;
#define FADE_MAX_MS 1000        /* un fondu qui ne finirait pas n'empêche pas la carte de dormir */
static uint32_t peek_since;
static bool enabled = true;
static bool standby_boot;
static char reset_text[48] = "inconnue";
static uint32_t awake_since;
static bool audio_cut;       /* le codec a été coupé pour la veille et pas encore rallumé */
static bool announced;
static volatile uint32_t slept_ms;   /* temps passé en Stop, que le tick FreeRTOS ne compte pas */
static bool modem_test_off;          /* recherche du bruit de fond : modem tenu éteint, poste éveillé */
static uint32_t stop_once(bool button_only);

/* Broches de réveil : joystick PK2..PK6 (actifs bas), tactile PK7 (INT actif bas), Wakeup PC13 */
#define JOY_PINS (GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6)
#define TS_PIN GPIO_PIN_7
static const IRQn_Type wake_irqs[] = {EXTI2_IRQn, EXTI3_IRQn, EXTI4_IRQn, EXTI9_5_IRQn, EXTI15_10_IRQn};

void power_init(void)
{
    uint32_t cpucr = PWR->CPUCR;
    standby_boot = (cpucr & (PWR_CPUCR_SBF | PWR_CPUCR_SBF_D1)) != 0;
    PWR->CPUCR |= PWR_CPUCR_CSSF;   /* efface les drapeaux Stop/Standby */
    /* La broche de réveil reste signalée tant que son drapeau n'est pas effacé */
    HAL_PWREx_DisableWakeUpPin(PWR_WAKEUP_PIN4);
    __HAL_PWR_CLEAR_WAKEUPFLAG(PWR_WAKEUP_FLAG_ALL);
    EXTI_D1->IMR2 &= ~(PWR_WAKEUP_PIN4 << EXTI_IMR2_IM55_Pos);
    if (standby_boot)
        LOG("power", "réveil après un arrêt profond (%s)", cpucr & PWR_CPUCR_SBF ? "système" : "domaine D1");

#if POWER_DEBUG
    HAL_DBGMCU_EnableDBGStopMode();
    HAL_DBGMCU_EnableDBGStandbyMode();
    DBGMCU->CR |= DBGMCU_CR_DBG_CKD1EN | DBGMCU_CR_DBG_CKD3EN;
#endif

    /* Cause du dernier redémarrage */
    uint32_t rsr = RCC->RSR;
    snprintf(reset_text, sizeof reset_text, "%s",
             rsr & RCC_RSR_IWDG1RSTF ? "chien de garde" : rsr & RCC_RSR_PORRSTF ? "mise sous tension"
             : rsr & RCC_RSR_BORRSTF ? "baisse de tension" : rsr & RCC_RSR_SFT1RSTF ? "redémarrage voulu ou arrêt sur erreur"
             : rsr & RCC_RSR_LPWR1RSTF ? "basse consommation" : rsr & RCC_RSR_PINRSTF ? "broche de reset" : "inconnue");
    /* Un chien de garde : le poste s'était figé. C'est une erreur à retrouver dans le journal. */
    if (rsr & RCC_RSR_IWDG1RSTF)
        LOGE("power", "redémarrage par le chien de garde : le poste ne répondait plus");
    LOG("power", "reset :%s%s%s%s%s%s", rsr & RCC_RSR_IWDG1RSTF ? " chien-de-garde" : "",
        rsr & RCC_RSR_SFT1RSTF ? " logiciel" : "", rsr & RCC_RSR_PORRSTF ? " mise-sous-tension" : "",
        rsr & RCC_RSR_PINRSTF ? " broche" : "", rsr & RCC_RSR_BORRSTF ? " BOR" : "",
        rsr & RCC_RSR_LPWR1RSTF ? " basse-conso" : "");
    RCC->RSR |= RCC_RSR_RMVF;

    /* Chien de garde : 32 s (LSI 32 kHz / 256 × 4096). Il est gelé en Standby (option
     * FZ_IWDG_SDBY = 0) et tourne en Stop : le réveil RTC toutes les 15 s le recharge. */
    hiwdg.Instance = IWDG1;
    hiwdg.Init.Prescaler = IWDG_PRESCALER_256;
    hiwdg.Init.Reload = 4095;
    hiwdg.Init.Window = IWDG_WINDOW_DISABLE;
    HAL_IWDG_Init(&hiwdg);

    /* Broches de réveil en interruption ; les IRQ ne sont autorisées que pendant le sommeil */
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOK_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    g.Pin = JOY_PINS | TS_PIN;
    g.Mode = GPIO_MODE_IT_FALLING;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOK, &g);
    g.Pin = GPIO_PIN_13;
    g.Mode = GPIO_MODE_IT_RISING;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &g);
    for (unsigned i = 0; i < sizeof wake_irqs / sizeof wake_irqs[0]; i++)
        HAL_NVIC_SetPriority(wake_irqs[i], 6, 0);

    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
    HAL_NVIC_SetPriority(RTC_Alarm_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
}

const char *power_reset_text(void)
{
    return reset_text;
}

void power_modem_test(bool off)
{
    modem_test_off = off;
}

bool power_woke_from_standby(void)
{
    return standby_boot;
}

void power_kick(void)
{
    HAL_IWDG_Refresh(&hiwdg);
}

void power_request(int level)
{
    if (enabled && level >= PLATFORM_LP_CLOCK && level <= PLATFORM_LP_OFF)
        request = (uint8_t)(level + 1);
}

void power_enable(bool on)
{
    enabled = on;
    if (!on)
        request = 0;
}

/* Temporisateur de réveil RTC. Le drapeau WUTF doit être effacé avant : la ligne EXTI réagit
 * sur front montant, un drapeau resté levé (reset pendant un sommeil) bloquerait tout réveil. */
static HAL_StatusTypeDef start_wut(uint32_t seconds)
{
    HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(&hrtc, RTC_FLAG_WUTF);
    __HAL_RTC_WAKEUPTIMER_EXTI_CLEAR_FLAG();
    NVIC_ClearPendingIRQ(RTC_WKUP_IRQn);
    return HAL_RTCEx_SetWakeUpTimer_IT(&hrtc, seconds - 1, RTC_WAKEUPCLOCK_CK_SPRE_16BITS);
}

/* Essai du temporisateur de réveil RTC sans dormir : 3 s, retourne la cause observée */
uint32_t power_test_wut(void)
{
    wake_reason = 0;
    HAL_StatusTypeDef st = start_wut(3);
    LOG("power", "WUT : %d, ISR=%08lx CR=%08lx", st, (unsigned long)RTC->ISR, (unsigned long)RTC->CR);
    vTaskDelay(pdMS_TO_TICKS(3500));
    LOG("power", "après 3,5 s : cause %lu, ISR=%08lx, EXTI IMR1=%08lx PR1=%08lx", (unsigned long)wake_reason,
        (unsigned long)RTC->ISR, (unsigned long)EXTI_D1->IMR1, (unsigned long)EXTI_D1->PR1);
    HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    return wake_reason;
}

/* Éteint le modem Bluetooth et attend qu'il le soit (3 s au plus) : écran éteint ou essai, personne
 * n'attend l'interface. power_poll() le rallume dès que plus aucune veille n'est demandée. */
static void modem_off_wait(void)
{
    for (int i = 0; i < 300 && !btlink_suspend(); i++)
        vTaskDelay(pdMS_TO_TICKS(10));
}

uint32_t power_sleep_once(void)
{
    modem_off_wait();
    audio_out_power(false);   /* le Stop arrête la PLL du codec : il doit être relancé ensuite */
    uint32_t why = stop_once(false);
    audio_out_power(true);
    awake_since = xTaskGetTickCount();
    return why;
}

uint32_t power_slept_ms(void)
{
    return slept_ms;
}

/* Alarme A : réveil matériel (préchauffage du réveil, 90 s avant l'heure) */
void power_set_alarm(int64_t utc)
{
    HAL_RTC_DeactivateAlarm(&hrtc, RTC_ALARM_A);
    if (utc <= 0)
        return;
    /* Le RTC compte en UTC ; l'alarme porte sur le jour de la semaine (réveil < 7 jours) */
    int64_t days = utc / 86400, sec = utc % 86400;
    RTC_AlarmTypeDef a = {0};
    a.AlarmTime.Hours = (uint8_t)(sec / 3600);
    a.AlarmTime.Minutes = (uint8_t)(sec / 60 % 60);
    a.AlarmTime.Seconds = (uint8_t)(sec % 60);
    a.AlarmMask = RTC_ALARMMASK_NONE;
    a.AlarmSubSecondMask = RTC_ALARMSUBSECONDMASK_ALL;
    a.AlarmDateWeekDaySel = RTC_ALARMDATEWEEKDAYSEL_WEEKDAY;
    a.AlarmDateWeekDay = (uint8_t)((days + 3) % 7 + 1);   /* 1 = lundi, comme clock_set_utc */
    a.Alarm = RTC_ALARM_A;
    HAL_RTC_SetAlarm_IT(&hrtc, &a, RTC_FORMAT_BIN);
}

void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *h)
{
    (void)h;
    wake_reason |= WAKE_ALARM;
}

void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *h)
{
    (void)h;
    wake_reason |= WAKE_RTC;
}

void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&hrtc);
}

void RTC_Alarm_IRQHandler(void)
{
    HAL_RTC_AlarmIRQHandler(&hrtc);
}

static void exti_irq(uint32_t pins)
{
    uint32_t pending = __HAL_GPIO_EXTI_GET_IT(pins);
    if (pending) {
        __HAL_GPIO_EXTI_CLEAR_IT(pending);
        wake_reason |= WAKE_USER | (pending & GPIO_PIN_13 ? WAKE_BUTTON : 0);
    }
}

void EXTI2_IRQHandler(void) { exti_irq(GPIO_PIN_2); }
void EXTI3_IRQHandler(void) { exti_irq(GPIO_PIN_3); }
void EXTI4_IRQHandler(void) { exti_irq(GPIO_PIN_4); }
void EXTI9_5_IRQHandler(void) { exti_irq(GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7); }
void EXTI15_10_IRQHandler(void) { exti_irq(GPIO_PIN_13); }

static void sdram_command(uint32_t mode)
{
    FMC_SDRAM_CommandTypeDef c = {0};
    c.CommandMode = mode;
    c.CommandTarget = FMC_SDRAM_CMD_TARGET_BANK2;
    c.AutoRefreshNumber = 1;
    HAL_SDRAM_SendCommand(&hsdram[0], &c, 0xFFFF);
}

/* Fréquence des bus à prendre en sortant du Stop, 0 = aucune (power_bus_change) */
static uint32_t bus_next;

/* Un cycle de sommeil en Stop ; retourne la cause du réveil */
/* button_only : seul le bouton Wakeup (et le RTC) réveille la carte, pas le tactile ni le
 * joystick (arrêt complet) */
static uint32_t stop_once(bool button_only)
{
    power_kick();
    wake_reason = 0;
    if (start_wut(bus_next ? 1 : WAKE_PERIOD_S) != HAL_OK) {
        /* Sans ce temporisateur, rien ne sortirait la carte du Stop à temps pour recharger le chien
         * de garde : on ne dort pas, et l'appelant réessaiera */
        static bool said;
        if (!said) {
            said = true;
            LOGE("power", "temporisateur de réveil RTC refusé : pas de Stop");
        }
        i2c_bus_check();   /* rétablit l'horloge du RTC si c'est elle qui manque */
        vTaskDelay(pdMS_TO_TICKS(200));
        return WAKE_RTC;
    }
    int64_t rtc_before = clock_utc();
    bool apb4_lost = false;
    /* Ce qui attend va en flash : le sommeil peut durer des heures. Le plus souvent il n'y a rien et
     * l'appel revient aussitôt ; au pire il laisse finir un effacement de bloc (une seconde). */
    journal_sync(1500);
    display_suspend();   /* lien DSI en ULPM (utilise HAL_Delay : avant de couper le tick) */

    vTaskSuspendAll();
    __disable_irq();
    __HAL_GPIO_EXTI_CLEAR_IT(JOY_PINS | TS_PIN | GPIO_PIN_13);
    for (unsigned i = 0; i < sizeof wake_irqs / sizeof wake_irqs[0]; i++) {
        NVIC_ClearPendingIRQ(wake_irqs[i]);
        if (!button_only || wake_irqs[i] == EXTI15_10_IRQn)
            HAL_NVIC_EnableIRQ(wake_irqs[i]);
    }
    SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk;
    HAL_SuspendTick();
    sdram_command(FMC_SDRAM_CMD_SELFREFRESH_MODE);

    HAL_PWREx_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI, PWR_D1_DOMAIN);

    /* Au réveil : horloges sur HSI → on relance HSE et les PLL */
    if (bus_next)
        system_bus_select(bus_next);
    system_clock_restore();
    /* Vu une fois à la sortie du Stop : les horloges APB4 du RTC et de l'I2C4 coupées (i2c_bus.h).
     * Sans celle du RTC, l'interruption d'alarme, servie juste après, ne verrait pas son drapeau et
     * le réveil serait manqué : on les rétablit avant de rendre la main aux interruptions. */
    if ((RCC->APB4ENR & (RCC_APB4ENR_RTCAPBEN | RCC_APB4ENR_I2C4EN)) != (RCC_APB4ENR_RTCAPBEN | RCC_APB4ENR_I2C4EN)) {
        __HAL_RCC_RTC_CLK_ENABLE();
        __HAL_RCC_I2C4_CLK_ENABLE();
        apb4_lost = true;
    }
    sdram_command(FMC_SDRAM_CMD_NORMAL_MODE);
    if (bus_next)
        system_bus_settle();
    cpuclk_slept();      /* la mesure de la charge ne doit pas compter ce sommeil comme du travail */
    HAL_ResumeTick();
    SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk;
    __enable_irq();   /* les interruptions de réveil en attente s'exécutent ici */
    display_resume();
    for (unsigned i = 0; i < sizeof wake_irqs / sizeof wake_irqs[0]; i++)
        HAL_NVIC_DisableIRQ(wake_irqs[i]);
    xTaskResumeAll();
    i2c_bus_check();
    if (apb4_lost)
        LOGW("power", "horloges APB4 coupées à la sortie du Stop : relancées avant les interruptions");

    HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    /* Durée du sommeil, à la seconde : l'interface en a besoin, son temps ne doit pas se figer */
    int64_t dt = clock_utc() - rtc_before;
    if (dt > 0 && dt < 3600)
        slept_ms += (uint32_t)dt * 1000u;
    power_kick();
    return wake_reason;
}

/* Un réveil est-il imminent, ou son heure déjà passée sans qu'il ait sonné ? */
static bool alarm_close(void)
{
    int64_t utc;
    return clock_is_set() && app_next_alarm(&utc, NULL) && utc - clock_utc() <= ALARM_GUARD_S;
}

/* Veille terminée ou annulée, par quelque chemin que ce soit : le son revient */
static void wake_done(void)
{
    if (audio_cut) {
        audio_out_power(true);
        audio_cut = false;
    }
    announced = false;
}

static bool button_pressed(void)
{
    return HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_13) == GPIO_PIN_SET;
}

/* Bouton enfoncé pendant au moins `ms` (la sortie de Stop prend ~2 ms, l'appui est en cours) */
static bool button_held(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        if (!button_pressed())
            return false;
        HAL_Delay(1);
    }
    return true;
}

/* Arrêt complet : écran éteint (dalle en sommeil), radio, dongle et codec coupés, processeur
 * en Stop. Seuls le bouton Wakeup et l'alarme RTC d'un réveil le relancent ; le RTC réveille
 * aussi la carte toutes les 15 s, un instant, pour recharger le chien de garde.
 * (Le Standby n'est pas utilisé : le M4 étant arrêté, seul le domaine D1 peut y entrer, et sa
 * sortie par la broche de réveil s'est montrée peu fiable. En Stop, la mémoire est conservée
 * et le retour est immédiat.) */
static void deep_off(void)
{
    LOG("power", "arrêt complet");
    btlink_suspend();    /* le modem s'éteint pendant que la radio s'arrête */
    for (int i = 0; i < 40; i++) {
        radio_status_t rs;
        radio_get_status(&rs);
        if (rs.state == RADIO_OFF || rs.state == RADIO_ERROR)
            break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    power_kick();        /* la boucle principale, qui recharge le chien de garde, ne tourne plus */
    modem_off_wait();
    audio_out_power(false);
    display_off();
    power_kick();
    /* Bouton relâché et stable depuis 300 ms : sinon les rebonds du relâchement (fronts
     * montants) réveilleraient aussitôt la carte */
    for (int calm = 0, i = 0; calm < 30 && i < 1000; i++) {
        calm = button_pressed() ? 0 : calm + 1;
        vTaskDelay(pdMS_TO_TICKS(10));
        if (i % 100 == 99)
            power_kick();
    }

    uint32_t why;
    for (;;) {
        /* L'alarme RTC ne réveille que si elle tombe pendant le Stop. Arrêt demandé moins de 90 s
         * avant un réveil, ou alarme tombée pendant les préparatifs ci-dessus : app_tick ne tourne
         * pas ici, c'est donc l'heure du prochain réveil qui fait foi, relue à chaque réveil RTC. */
        if (alarm_close()) {
            why = WAKE_ALARM;
            break;
        }
        why = stop_once(true);
        if (why & WAKE_ALARM)
            break;
        /* un vrai appui dure : le bouton doit être encore enfoncé au réveil */
        if ((why & WAKE_BUTTON) && button_held(30))
            break;
    }

    display_on();
    /* display_on() laisse l'image éteinte jusqu'au prochain réglage de l'éclairage : oublier les
     * niveaux mémorisés, sinon un niveau identique à celui d'avant n'est jamais renvoyé à la dalle */
    platform_backlight(0);
    app_display_restored();
    lv_obj_invalidate(lv_screen_active());   /* redessine tout l'écran */
    audio_out_power(true);
    audio_cut = false;
    awake_since = xTaskGetTickCount();
    if (why & WAKE_BUTTON) {
        input_ignore_press();   /* l'appui qui a réveillé ne doit pas allumer la radio */
        app_user_activity();
    }
    LOG("power", "sortie de l'arrêt complet (%s)", why & WAKE_BUTTON ? "bouton" : "alarme");
}

/* La dalle dort pour la veille écran éteint (display_off fait), d'un passage à l'autre */
static bool dark;

bool power_screen_asleep(void)
{
    return dark;
}

/* Fin de la veille écran éteint : la dalle se réveille. display_on() laisse l'image éteinte jusqu'au
 * prochain réglage de l'éclairage : on fait oublier les niveaux mémorisés, sinon un niveau identique
 * à celui d'avant ne serait jamais renvoyé à la dalle. */
static void dark_end(void)
{
    if (!dark)
        return;
    dark = false;
    display_on();
    platform_backlight(0);
    app_display_restored();
    lv_obj_invalidate(lv_screen_active());
    awake_since = xTaskGetTickCount();
}

/* Avant d'endormir la dalle : l'éclairage descend par paliers (app.c), et l'on attend qu'il soit à zéro,
 * FADE_MAX_MS au plus. true : la dalle peut dormir. */
static bool fade_dark(void)
{
    TickType_t now = xTaskGetTickCount();
    if (app_fade_dark()) {
        fading = false;
        return true;
    }
    if (!fading) {
        fading = true;
        fade_since = now;
    }
    if (now - fade_since < pdMS_TO_TICKS(FADE_MAX_MS))
        return false;
    fading = false;
    return true;
}

/* Son coupé, dalle endormie */
static void dark_begin(bool touch)
{
    if (!announced) {
        announced = true;
        LOG("power", "veille, écran éteint%s", touch ? " (un toucher montre l'heure)" : "");
    }
    power_kick();
    audio_out_power(false);
    audio_cut = true;
    display_off();
    dark = true;
    (void)display_touch_asleep();   /* un toucher noté lors d'une veille précédente ne compte plus */
    power_kick();
}

/* Veille écran éteint, un passage : au plus un mode Stop, puis retour à la boucle principale, comme
 * dans la veille à l'heure affichée (réveils, remise à l'heure nocturne et sauvegarde des réglages
 * continuent de tourner entre deux sommeils). La dalle dort, le son, le récepteur et le modem sont
 * coupés. Ce qui la distingue de l'arrêt complet :
 *   - le bouton rallume la radio d'un seul appui (tenu LONG_PRESS_MS : arrêt complet) ;
 *   - si `touch`, toucher l'écran montre l'heure PEEK_MS, puis l'écran s'éteint de nouveau. Le
 *     contrôleur du tactile reste alimenté quand la dalle dort ; son interruption sort la carte du
 *     Stop, comme dans la veille à l'heure affichée. */
static void dark_step(bool touch)
{
    uint32_t why = 0;
    /* Un réveil imminent ne doit pas trouver la carte en Stop. L'application retire d'elle-même sa
     * demande deux minutes avant ; ceci la double, comme dans l'arrêt complet : l'écran revient. */
    if (alarm_close()) {
        why = WAKE_ALARM;
    } else if (!dark) {
        dark_begin(touch);
    }
    /* Bouton déjà enfoncé (pendant l'extinction de la dalle, ou pendant un tour de boucle entre deux
     * sommeils) : son front est passé, il ne réveillerait plus la carte. Il compte tout de suite.
     * De même un toucher vu par le pilote de l'écran pendant que la dalle dormait. */
    if (!why && button_pressed())
        why = WAKE_BUTTON;
    if (!why && display_touch_asleep() && touch)
        why = WAKE_USER;
    if (!why) {
        uint32_t w = stop_once(!touch);
        awake_since = xTaskGetTickCount();
        if (w & WAKE_ALARM)
            why = WAKE_ALARM;
        else if ((w & WAKE_BUTTON) && button_held(30))
            why = WAKE_BUTTON;      /* un vrai appui dure : le bouton est encore enfoncé au réveil */
        else if (touch && (w & WAKE_USER) && !(w & WAKE_BUTTON))
            why = WAKE_USER;        /* écran (ou joystick) */
        else
            return;                 /* réveil du RTC : un tour de boucle, et l'on se rendort */
    }

    if (why == WAKE_BUTTON) {
        uint32_t held = 0;
        while (button_pressed() && held < LONG_PRESS_MS) {
            vTaskDelay(pdMS_TO_TICKS(10));
            held += 10;
            if (held % 500 == 0)
                power_kick();
        }
        if (held >= LONG_PRESS_MS) {
            /* L'arrêt complet, redemandé, attendra le relâchement ; il a sa propre gestion de la
             * dalle, qui dort déjà */
            LOG("power", "bouton tenu : arrêt complet");
            dark = false;
            request = REQ_NONE;
            /* input.c n'a pas vu cet appui long : sans cela, le relâchement compterait pour un appui
             * bref au premier tour de boucle après l'arrêt complet, et rallumerait la radio (à la
             * sortie par un réveil, une minute et demie avant l'heure) */
            input_ignore_press();
            app_deep_off();
            return;
        }
    }

    dark_end();
    if (why == WAKE_USER) {
        /* L'heure, quelques secondes. La veille reste demandée : ni le son ni le modem ne sont
         * rallumés pour si peu. Le toucher qui a réveillé n'est pas transmis à l'interface ; un
         * second, pendant que l'heure est affichée, est une vraie activité et annule la veille. */
        peeking = true;
        peek_since = awake_since;
        display_touch_swallow();
        app_peek();
        return;
    }
    request = REQ_NONE;     /* le son et le modem reviennent au passage suivant, par wake_done() */
    if (why == WAKE_BUTTON) {
        input_ignore_press();   /* déjà pris en compte ici : pas une seconde fois par input.c */
        app_user_activity();
        app_radio_on();
    }
    LOG("power", "sortie de la veille écran éteint (%s)", why == WAKE_BUTTON ? "bouton : radio" : "alarme");
}

static uint32_t bus_wanted;
static TickType_t bus_since;

/* Ce que la veille respecte aussi ne doit pas être interrompu */
static bool bus_refused(void)
{
    return fwupdate_busy() || fwupdate_hold() || sons_rx_active() || majauto_hold() || bugctl_hold() || alarm_close();
}

bool power_bus_change(uint32_t khz)
{
    if (!system_bus_allowed(khz) || bus_refused())
        return false;
    bus_since = xTaskGetTickCount();
    bus_wanted = khz;
    return true;
}

/* Le changement de fréquence demandé, d'un trait. Le chemin est celui d'une veille : tout ce qui
 * dépend des horloges est arrêté, le Stop les coupe, et le réveil les relance. */
static void bus_change(void)
{
    uint32_t khz = bus_wanted;
    bus_wanted = 0;
    if (khz == system_bus_khz())
        return;
    if (bus_refused()) {        /* commencé depuis la demande */
        LOG("power", "fréquence des bus : pas maintenant (mise à jour, déclaration d'un bug ou réveil proche)");
        return;
    }
    bool listening = app_mode() == APP_RADIO;
    radio_stop();
    radio_status_t rs;
    for (int i = 0; i < 300; i++) {         /* un accord en cours peut durer dix secondes */
        radio_get_status(&rs);
        if (rs.state == RADIO_OFF || rs.state == RADIO_ERROR)
            break;
        vTaskDelay(pdMS_TO_TICKS(50));
        if (i % 20 == 19)
            power_kick();
    }
    if (rs.state == RADIO_OFF || rs.state == RADIO_ERROR) {
        modem_off_wait();                   /* power_poll le rallume ensuite, comme après une veille */
        power_kick();
        audio_out_power(false);
        bus_next = khz;
        stop_once(false);
        bus_next = 0;
        audio_out_power(true);
        log_retime();
        awake_since = xTaskGetTickCount();
    }
    if (system_bus_khz() == khz)
        LOG("power", "fréquence des bus : %lu,%lu MHz, sans redémarrer", (unsigned long)(khz / 1000u),
            (unsigned long)(khz % 1000u / 100u));
    else
        LOGW("power", "fréquence des bus inchangée : le récepteur ou l'horloge n'ont pas pu s'arrêter");
    if (listening)
        app_radio_on();
}

void power_poll(void)
{
    /* un court instant laisse l'écran afficher ce qui se passe avant de se figer */
    if (bus_wanted && !request && xTaskGetTickCount() - bus_since >= pdMS_TO_TICKS(400)) {
        bus_change();
        return;
    }
    if (!request) {
        peeking = false;
        fading = false;
        dark_end();          /* veille écran éteint annulée (toucher, réveil qui se prépare, notification) */
        wake_done();
        if (modem_test_off)
            btlink_suspend();    /* recherche du bruit de fond : le modem reste éteint, poste éveillé */
        else
            btlink_resume();     /* sans effet si le modem est déjà allumé */
        return;
    }
    /* Endormie ou arrêtée, la radio ne reçoit plus rien du modem. Fichier en cours de réception,
     * installation imminente ou nouvelle version pas encore confirmée : la demande attend. Un arrêt
     * complet ainsi retardé s'annule si l'on retouche l'écran entre-temps. */
    if (fwupdate_busy() || sons_rx_active()) {     /* ou un son de l'utilisateur, déposé dans la page */
        if (!app_low_power_wanted())
            request = 0;
        return;
    }
    if (request == REQ_OFF) {
        request = 0;
        peeking = false;
        dark = false;        /* l'arrêt complet endort et réveille la dalle lui-même */
        majauto_cancel();        /* recherche d'une nouvelle version en cours : abandonnée */
        if (fwupdate_key()[0])
            fwupdate_mode(false);    /* arrêt complet : le mode mise à jour s'arrête avec la radio */
        deep_off();
        return;
    }
    /* La veille n'a de sens qu'en mode veille de l'application, et tant que personne ne touche
     * l'écran. Si la radio travaille (remise à l'heure), on attend qu'elle ait fini. La demande
     * tombe ici ; le son est rallumé au passage suivant, par wake_done(). */
    if (!app_low_power_wanted()) {
        request = 0;
        return;
    }
    /* Recherche d'une nouvelle version, ou installation automatique : le module est rallumé s'il
     * dormait, et la radio ne s'endort pas. L'écran reste comme il est ; éteint, un toucher montre
     * l'heure comme d'habitude, six secondes. */
    if (majauto_hold()) {
        btlink_resume();
        if (dark && request == REQ_DARK_TOUCH && display_touch_asleep()) {
            dark_end();
            peeking = true;
            peek_since = xTaskGetTickCount();
            display_touch_swallow();
            app_peek();
        } else if (peeking && xTaskGetTickCount() - peek_since >= pdMS_TO_TICKS(PEEK_MS) && fade_dark()) {
            peeking = false;    /* (l'heure s'est éteinte en fondu) */
            dark_begin(true);
        }
        return;
    }
    /* Mode mise à jour lancé : pas de veille, le modem doit pouvoir passer un fichier */
    if (fwupdate_hold())
        return;
    /* Bug en cours de déclaration : le module lit le journal et envoie le ticket */
    if (bugctl_hold())
        return;
    /* La page du module est ouverte, avec sa télécommande : éteindre le module fermerait la page, et le
     * poste ne pourrait plus être rallumé de là. Elle fermée, la veille suit vingt secondes après.
     * Réglage « l'écran s'éteint » : tant que le module est gardé la dalle ne dort pas, donc l'heure
     * reste affichée ; sans cela le toucher agirait sur un écran noir. Une fois la dalle endormie
     * (le poste s'est réveillé de lui-même, pour chercher une mise à jour), la page ne retient plus rien. */
    if (!dark && telctl_hold()) {
        if (request != REQ_CLOCK)
            app_peek();     /* (heure affichée en permanence : rien à rallumer, et rien à tenir éveillé) */
        return;
    }
    /* Le téléphone joue sur le poste : la veille couperait le Bluetooth, donc la musique */
    btctl_status_t bt;
    btctl_get(&bt);
    if (bt.phone && bt.phone_playing)
        return;
    radio_status_t rs;
    radio_get_status(&rs);
    if (rs.state != RADIO_OFF && rs.state != RADIO_ERROR)
        return;
    /* Écran éteint, un toucher a montré l'heure : elle reste affichée PEEK_MS */
    if (peeking) {
        if (xTaskGetTickCount() - peek_since < pdMS_TO_TICKS(PEEK_MS))
            return;
        peeking = false;
    }
    /* Laisser l'interface finir de dessiner après un réveil (changement de minute) */
    if (xTaskGetTickCount() - awake_since < pdMS_TO_TICKS(120))
        return;
    /* Veille écran éteint, dalle encore allumée (l'heure montrée un instant, ou gardée par la page du
     * module) : elle s'éteint en fondu d'abord. Avant l'arrêt du modem : un toucher pendant le fondu annule
     * la veille sans qu'il ait à redémarrer. */
    if (request != REQ_CLOCK && !dark && !fade_dark())
        return;
    /* Le modem Bluetooth dort en même temps que la radio. Son arrêt prend jusqu'à 1,5 s la première
     * fois : l'interface tourne pendant ce temps, et un toucher annule la veille. */
    if (!btlink_suspend())
        return;

    if (request != REQ_CLOCK) {
        dark_step(request == REQ_DARK_TOUCH);
        return;
    }
    dark_end();              /* le réglage a changé entre-temps : l'heure reste affichée */
    if (!announced) {
        announced = true;
        LOG("power", "veille basse consommation (Stop)");
    }
    audio_out_power(false);
    audio_cut = true;
    uint32_t why = stop_once(false);
    awake_since = xTaskGetTickCount();
    if (why & (WAKE_USER | WAKE_ALARM)) {
        request = 0;
        wake_done();
        if (why & WAKE_USER)
            app_user_activity();
        LOG("power", "réveil (%s)", why & WAKE_USER ? "utilisateur" : "alarme");
    }
}
