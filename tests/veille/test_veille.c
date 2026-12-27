/* Veille de la radio (firmware/App/power/power.c) sur le poste : le vrai power_poll() et le vrai
 * arrêt complet, face à un mode Stop simulé. Chaque passage en Stop se termine par l'événement que
 * l'essai a choisi : temporisateur RTC (15 s), alarme RTC, toucher ou bouton.
 *
 * Ce que l'essai surveille surtout : le codec audio est rallumé à toute sortie de veille (un réveil
 * muet est le pire défaut d'un réveil), et un réveil imminent n'est jamais manqué par l'arrêt complet.
 */
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "app.h"
#include "audio_out.h"
#include "btctl.h"
#include "btlink.h"
#include "clock.h"
#include "display.h"
#include "fwupdate.h"
#include "i2c_bus.h"
#include "input.h"
#include "lvgl.h"
#include "main.h"
#include "platform.h"
#include "power.h"
#include "radio.h"
#include "stm32h747i_discovery_sdram.h"

int verbose;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ÉCHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

/* ---------------------------------------------------------------- matériel et reste du poste */

PWR_TypeDef pwr; EXTI_TypeDef exti; DBGMCU_TypeDef dbgmcu; RCC_TypeDef rcc; RTC_TypeDef rtc;
SysTick_TypeDef systick; GPIO_TypeDef gpio_c, gpio_k; IWDG_TypeDef iwdg1;
RTC_HandleTypeDef hrtc; SDRAM_HandleTypeDef hsdram[1];
uint32_t exti_pending;

static uint32_t tick;                /* tick FreeRTOS : figé en Stop */
static int64_t utc = 1793000000;     /* horloge RTC : elle, continue */
static uint32_t since_kick;          /* secondes réelles depuis le dernier rechargement du chien de garde */
static int stops;                    /* passages en Stop */
static int journal_syncs;            /* rangements du journal demandés (storage/journal.c) */
static int stops_total, load_resyncs;   /* depuis le début : chaque Stop doit faire oublier la mesure de charge en cours */
void cpuclk_slept(void) { load_resyncs++; }
static bool wut_ok = true, button, apb4_cut;
static uint32_t button_until, modem_slow_until;   /* bouton tenu, modem lent à s'éteindre : jusqu'à ce tick */
enum { EV_RTC, EV_ALARM, EV_TOUCH, EV_BUTTON, EV_TAP };   /* EV_BUTTON : bouton tenu ; EV_TAP : appui de 0,2 s */
static int next_event = EV_RTC, pending_event = -1;
static int event_after = 15;         /* secondes de Stop avant l'événement */
static int plan_event, plan_stops;   /* événement qui terminera le n-ième Stop à venir (0 = aucun de prévu) */
static int peeks, swallows, radio_on_calls, deep_off_calls, ignore_calls;
static uint32_t tick_at_reset;

static bool audio = true, screen = true, modem = true, lp_wanted, bt_playing, upd_busy, son_rx;
static char upd_key[12];
static int activities, audio_on_calls, mode_off_calls;
static radio_state_t radio = RADIO_OFF;
static int64_t alarm_utc;            /* prochain réveil, 0 = aucun */

static void real_time(uint32_t s)
{
    utc += s;
    since_kick += s;
    /* Le chien de garde mord à 32 s. Avec le temps d'allumage et d'extinction de l'écran, que l'essai
     * ne compte pas, on exige un rechargement toutes les 26 s au plus. */
    if (since_kick > 26) {
        printf("ÉCHEC : chien de garde non rechargé depuis %u s\n", since_kick);
        fails++;
        since_kick = 0;
    }
}

TickType_t xTaskGetTickCount(void) { return tick; }
void vTaskDelay(TickType_t n) { tick += n; static uint32_t ms; ms += n; real_time(ms / 1000); ms %= 1000; }
void HAL_Delay(uint32_t ms) { vTaskDelay(ms); }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h) { since_kick = 0; return HAL_OK; }
static uint32_t last_wut;            /* durée du Stop demandée au RTC, en secondes */
HAL_StatusTypeDef HAL_RTCEx_SetWakeUpTimer_IT(RTC_HandleTypeDef *h, uint32_t n, uint32_t clk) { last_wut = n + 1; return wut_ok ? HAL_OK : HAL_ERROR; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin)
{
    return g == GPIOC && (button || tick < button_until) ? GPIO_PIN_SET : GPIO_PIN_RESET;
}
/* Fréquence des bus : choisie, prise par la relance des horloges, puis réglages qui en dépendent */
static uint32_t bus_chosen = 200000, bus_real = 200000, bus_settled = 200000;
static int retimes;
uint32_t system_bus_khz(void) { return bus_chosen; }
bool system_bus_allowed(uint32_t khz) { return khz == 200000 || khz == 170000 || khz == 162500; }
void system_bus_select(uint32_t khz) { CHECK(!audio && pending_event >= 0); bus_chosen = khz; }
void system_bus_settle(void) { CHECK(bus_real == bus_chosen && pending_event >= 0); bus_settled = bus_real; }
void log_retime(void) { CHECK(bus_settled == bus_real); retimes++; }
void system_clock_restore(void) { bus_real = bus_chosen; if (apb4_cut) rcc.APB4ENR = 2; }

void EXTI9_5_IRQHandler(void);
void EXTI15_10_IRQHandler(void);
void RTC_WKUP_IRQHandler(void);
void RTC_Alarm_IRQHandler(void);

void HAL_PWREx_EnterSTOPMode(uint32_t r, uint32_t e, uint32_t d)
{
    stops++;
    CHECK(journal_syncs == stops_total + 1);   /* le journal est rangé en flash avant chaque sommeil */
    CHECK(load_resyncs == stops_total);   /* le Stop précédent a bien été signalé à la mesure de la charge */
    stops_total++;
    CHECK(!audio);                   /* on ne dort pas codec allumé : sa PLL s'arrête */
    CHECK(!modem || tick < modem_slow_until);   /* ni modem allumé, sauf s'il a dépassé son délai */
    int ev = next_event, after = event_after;
    if (plan_stops > 0 && --plan_stops == 0) {
        ev = plan_event;
        after = 5;
    }
    /* l'alarme RTC tombe d'elle-même si son heure arrive pendant ce Stop */
    if (alarm_utc && alarm_utc - 90 > utc && alarm_utc - 90 <= utc + after) {
        after = (int)(alarm_utc - 90 - utc);
        ev = EV_ALARM;
    }
    real_time((uint32_t)after);
    next_event = EV_RTC;
    event_after = 15;
    pending_event = ev;              /* l'interruption attend que le programme les rétablisse */
}

void host_enable_irq(void)
{
    int ev = pending_event;
    pending_event = -1;
    if (ev == EV_RTC) {
        RTC_WKUP_IRQHandler();
    } else if (ev == EV_ALARM) {
        /* sans l'horloge APB du RTC, le gestionnaire ne voit pas le drapeau : l'alarme est perdue */
        if (rcc.APB4ENR & RCC_APB4ENR_RTCAPBEN)
            RTC_Alarm_IRQHandler();
    } else if (ev == EV_TOUCH) {
        exti_pending |= GPIO_PIN_7;
        EXTI9_5_IRQHandler();
    } else if (ev == EV_BUTTON) {
        button = true;
        exti_pending |= GPIO_PIN_13;
        EXTI15_10_IRQHandler();
    } else if (ev == EV_TAP) {
        button_until = tick + 200;
        exti_pending |= GPIO_PIN_13;
        EXTI15_10_IRQHandler();
    }
}

bool app_low_power_wanted(void) { return lp_wanted; }
void app_user_activity(void) { activities++; lp_wanted = false; }
bool app_next_alarm(int64_t *u, int *i) { if (alarm_utc && u) *u = alarm_utc; return alarm_utc != 0; }
void app_display_restored(void) {}
void app_peek(void) { peeks++; }
/* L'éclairage qui descend avant que la dalle dorme (app.c) : il lui faut `fade_left` appels pour arriver à
 * zéro ; -1 : il n'y arrive jamais */
static int fade_left, fade_calls;
bool app_fade_dark(void)
{
    fade_calls++;
    if (fade_left < 0)
        return false;
    if (fade_left > 0) {
        fade_left--;
        return false;
    }
    return true;
}
void app_radio_on(void) { radio_on_calls++; }
static app_mode_t mode = APP_STANDBY;
app_mode_t app_mode(void) { return mode; }
/* comme app.c : l'arrêt complet est redemandé ; ici le doigt se lève alors, et un appui bref
 * relancera le poste au troisième Stop */
void app_deep_off(void)
{
    CHECK(ignore_calls == 1);          /* input.c a été prévenu : la fin de cet appui ne rallumera pas la radio */
    deep_off_calls++;
    lp_wanted = true;
    button = false;
    plan_event = EV_TAP;
    plan_stops = 3;
    power_request(PLATFORM_LP_OFF);
}
void display_touch_swallow(void) { swallows++; }
static bool touch_seen_asleep;       /* le pilote de l'écran a vu un toucher, dalle endormie, entre deux sommeils */
bool display_touch_asleep(void) { bool t = touch_seen_asleep; touch_seen_asleep = false; return t; }
void audio_out_power(bool on) { audio_on_calls += on && !audio; audio = on; }
void btctl_get(btctl_status_t *s) { memset(s, 0, sizeof *s); s->phone = s->phone_playing = bt_playing; }
bool btlink_suspend(void)
{
    if (tick < modem_slow_until)
        return false;
    modem = false;
    return true;
}
void btlink_resume(void) { modem = true; }
int64_t clock_utc(void) { return utc; }
bool clock_is_set(void) { return true; }
void display_suspend(void) {}
void display_resume(void) {}
void display_off(void) { screen = false; }
void display_on(void) { screen = true; }
bool fwupdate_busy(void) { return upd_busy; }
/* journal (storage/journal.c) : ce qui attend est rangé en flash avant chaque sommeil */
void journal_sync(uint32_t ms) { journal_syncs++; }
/* un son de l'utilisateur arrive par la page de configuration (audio/sons.c) */
bool sons_rx_active(void) { return son_rx; }
bool fwupdate_hold(void) { return upd_busy || upd_key[0]; }
const char *fwupdate_key(void) { return upd_key; }
void fwupdate_mode(bool on) { if (!on) { upd_key[0] = 0; mode_off_calls++; } }
static bool gh_hold;                  /* recherche ou installation d'une version publiée sur GitHub */
static int gh_cancels;
bool majauto_hold(void) { return gh_hold; }
static bool bug_hold;                 /* un bug est en cours de déclaration (bt/bugctl.c) */
bool bugctl_hold(void) { return bug_hold; }
static bool tel_hold;                 /* la page du module est ouverte (bt/telctl.c) */
bool telctl_hold(void) { return tel_hold; }
void majauto_cancel(void) { gh_cancels += gh_hold; gh_hold = false; }
void i2c_bus_check(void) { rcc.APB4ENR |= RCC_APB4ENR_RTCAPBEN | RCC_APB4ENR_I2C4EN; }
void input_ignore_press(void) { ignore_calls++; }
lv_obj_t *lv_screen_active(void) { return NULL; }
void lv_obj_invalidate(lv_obj_t *o) {}
void platform_backlight(uint8_t p) {}
static uint32_t radio_busy_until;
void radio_get_status(radio_status_t *s) { s->state = tick < radio_busy_until ? RADIO_PLAYING : radio; }
static uint32_t radio_stop_ms = 300; /* temps que met la radio à s'arrêter */
static int radio_stops;
void radio_stop(void) { radio_stops++; radio_busy_until = tick + radio_stop_ms; radio = RADIO_OFF; }

/* ---------------------------------------------------------------- la boucle principale */

/* `n` tours de la boucle principale (10 ms chacun), comme main.c : le chien de garde y est rechargé */
static void loop(int n)
{
    for (int i = 0; i < n; i++) {
        power_kick();
        power_poll();
        vTaskDelay(10);
    }
}

static void reset(void)
{
    loop(3);                          /* laisse retomber une demande restée de l'essai précédent */
    power_enable(false);
    power_enable(true);
    lp_wanted = bt_playing = upd_busy = son_rx = button = apb4_cut = false;
    wut_ok = true;
    upd_key[0] = 0;
    gh_hold = bug_hold = tel_hold = false;
    gh_cancels = 0;
    radio = RADIO_OFF;
    alarm_utc = 0;
    next_event = EV_RTC;
    event_after = 15;
    rcc.APB4ENR = 0x10082;
    loop(3);
    CHECK(audio && modem);
    stops = activities = mode_off_calls = 0;
    peeks = swallows = radio_on_calls = deep_off_calls = ignore_calls = 0;
    fade_left = fade_calls = 0;
    touch_seen_asleep = false;
    plan_stops = 0;
    button_until = 0;
    tick_at_reset = tick;
}

/* L'application demande la veille, comme app.c après 20 s sans activité */
static void ask_sleep(void)
{
    lp_wanted = true;
    power_request(PLATFORM_LP_CLOCK);
}

/* Fait tourner la boucle principale jusqu'à ce que la condition soit vraie (dix minutes de boucle au plus) */
#define RUN_UNTIL(cond) do { int n_ = 0; while (!(cond) && n_++ < 60000) loop(1); CHECK(cond); } while (0)

static void title(const char *t) { printf("— %s\n", t); }

int main(int argc, char **argv)
{
    verbose = argc > 1;
    rcc.APB4ENR = 0x10082;

    title("veille ordinaire : le poste dort par tranches de 15 s, un toucher le réveille avec le son");
    reset();
    ask_sleep();
    loop(60);                          /* 12 tours d'attente après chaque réveil, puis Stop */
    CHECK(stops >= 3 && !audio && !modem);
    uint32_t before = power_slept_ms();
    next_event = EV_TOUCH;
    event_after = 4;
    loop(30);
    CHECK(audio && modem && activities == 1);
    CHECK(power_slept_ms() - before >= 4000);   /* le temps dormi est compté pour l'interface */
    int n = stops;
    loop(50);
    CHECK(stops == n);                 /* et il ne se rendort pas tout seul */

    title("réveil préparé entre deux Stop (pré-démarrage 90 s avant) : le son est rallumé");
    reset();
    ask_sleep();
    loop(40);
    CHECK(stops >= 1 && !audio);
    lp_wanted = false;                 /* app.c : pré-démarrage, plus de veille voulue */
    radio = RADIO_PLAYING;
    loop(5);
    CHECK(audio && modem);             /* le défaut d'origine : le codec restait coupé, réveil muet */

    title("toucher vu par la scrutation pendant un réveil bref du RTC : le son est rallumé");
    reset();
    ask_sleep();
    loop(40);
    CHECK(!audio);
    app_user_activity();               /* ui.c, sans passer par l'interruption de réveil */
    loop(3);
    CHECK(audio && modem);

    title("remise à l'heure nocturne, puis réveil : le son est rallumé");
    reset();
    ask_sleep();
    loop(40);
    radio = RADIO_TUNING;              /* 03:30 : la radio cherche l'heure, codec coupé */
    n = stops;
    loop(100);
    CHECK(stops == n && !audio);       /* pas de Stop pendant qu'elle travaille, pas de son non plus */
    lp_wanted = false;                 /* l'heure du réveil approche */
    loop(3);
    CHECK(audio);

    title("alarme RTC pendant le Stop : réveil immédiat, son rallumé, sans allumer l'écran");
    reset();
    ask_sleep();
    alarm_utc = utc + 90 + 40;         /* l'alarme RTC tombera dans 40 s */
    loop(200);
    CHECK(audio && modem && activities == 0);
    CHECK(utc <= alarm_utc - 80);      /* réveillé à l'heure de l'alarme, pas 15 s plus tard */

    title("le téléphone joue : pas de veille");
    reset();
    bt_playing = true;
    ask_sleep();
    loop(100);
    CHECK(stops == 0 && audio && modem);
    bt_playing = false;
    loop(40);
    CHECK(stops >= 1);

    title("son déposé dans la page de configuration : pas de veille avant qu'il soit rangé");
    reset();
    son_rx = true;
    ask_sleep();
    loop(100);
    CHECK(stops == 0 && audio && modem);
    son_rx = false;
    loop(40);
    CHECK(stops >= 1);

    title("mise à jour : ni veille ni arrêt pendant un transfert ; mode lancé, pas de veille");
    reset();
    upd_busy = true;
    ask_sleep();
    loop(100);
    CHECK(stops == 0 && audio && modem);
    upd_busy = false;
    snprintf(upd_key, sizeof upd_key, "12345678");
    loop(100);
    CHECK(stops == 0 && modem);
    upd_key[0] = 0;
    loop(40);
    CHECK(stops >= 1);

    title("bug en cours de déclaration : ni veille ni module coupé avant que le ticket soit parti");
    reset();
    bug_hold = true;
    ask_sleep();
    loop(100);
    CHECK(stops == 0 && modem);
    bug_hold = false;
    loop(40);
    CHECK(stops >= 1 && !modem);

    title("page du module ouverte (télécommande) : le module reste allumé en veille, puis s'éteint une fois la page fermée");
    reset();
    tel_hold = true;
    ask_sleep();
    loop(100);
    CHECK(stops == 0 && modem);
    tel_hold = false;
    loop(40);
    CHECK(stops >= 1 && !modem);

    title("page ouverte, réglage « l'écran s'éteint » : l'heure reste affichée tant que le module est gardé, pas d'écran noir qui réagit au toucher");
    reset();
    tel_hold = true;
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(100);
    CHECK(stops == 0 && modem && screen && peeks >= 1);     /* l'éclairage est rendu à l'application (app_peek) */
    tel_hold = false;
    loop(40);
    CHECK(stops >= 1 && !modem && !screen);                 /* page fermée : l'écran s'éteint, le module aussi */

    title("l'heure montrée un instant s'éteint en fondu : la dalle ne dort qu'une fois l'éclairage à zéro");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    plan_event = EV_TOUCH;
    plan_stops = 3;
    RUN_UNTIL(peeks == 1);              /* s'endort écran éteint ; au troisième Stop, un toucher */
    CHECK(screen && !modem && fade_calls > 0);      /* (l'entrée en veille avait déjà attendu le noir) */
    fade_calls = 0;
    loop(580);                          /* un peu moins de six secondes : l'heure est là, rien ne descend encore */
    CHECK(screen && fade_calls == 0);
    fade_left = 30;                     /* la descente prend 0,3 s */
    loop(40);
    CHECK(screen && fade_calls > 0);    /* elle a commencé, la dalle attend */
    {
        int n = stops;
        loop(30);
        CHECK(!screen && !modem && stops > n);      /* à zéro : la dalle dort, la carte aussi */
    }

    title("le fondu ne finit pas : la dalle dort quand même, une seconde après");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    plan_event = EV_TOUCH;
    plan_stops = 3;
    RUN_UNTIL(peeks == 1);
    fade_left = -1;
    loop(600 + 60);
    CHECK(screen);                      /* six secondes d'heure, puis 0,6 s de fondu : toujours allumée */
    loop(60);
    CHECK(!screen);                     /* passé une seconde, elle s'endort */
    fade_left = 0;

    title("page fermée, dalle encore allumée : elle s'éteint en fondu, et le module n'est coupé qu'ensuite");
    reset();
    tel_hold = true;
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(100);
    CHECK(modem && screen);
    tel_hold = false;
    fade_left = 30;
    loop(20);
    CHECK(modem && screen && stops == 0);       /* pendant le fondu, le module tourne encore */
    /* un toucher pendant le fondu : la veille est annulée, le module n'a pas eu à redémarrer */
    app_user_activity();
    loop(20);
    CHECK(modem && screen && stops == 0);
    /* la veille revient : le fondu repart de zéro, avec tout son temps */
    lp_wanted = true;
    fade_left = 30;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(20);
    CHECK(modem && screen);
    loop(60);
    CHECK(!screen && !modem);

    title("l'heure reste affichée : jamais de fondu vers le noir, la carte s'endort écran allumé");
    reset();
    fade_left = -1;                     /* (si on le lui demandait, l'éclairage ne descendrait jamais) */
    ask_sleep();
    loop(60);
    CHECK(stops >= 1 && screen && fade_calls == 0);
    /* et la page ouverte dans ce réglage ne fait pas « montrer l'heure » : elle y est déjà */
    reset();
    fade_left = -1;
    tel_hold = true;
    ask_sleep();
    loop(60);
    CHECK(stops == 0 && screen && peeks == 0 && fade_calls == 0);
    tel_hold = false;
    loop(60);
    CHECK(stops >= 1 && screen && fade_calls == 0);
    fade_left = 0;

    title("un fondu annulé tard, puis la veille revient : le nouveau fondu a de nouveau toute sa seconde");
    reset();
    tel_hold = true;
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(100);
    tel_hold = false;
    fade_left = -1;
    loop(90);                           /* 0,9 s d'un fondu qui ne finit pas */
    CHECK(screen);
    app_user_activity();                /* un toucher : veille annulée */
    loop(30);
    CHECK(screen && modem);
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(60);
    CHECK(screen);                      /* 0,6 s du nouveau fondu : la dalle attend encore */
    loop(60);
    CHECK(!screen);                     /* passé sa seconde, elle dort */
    fade_left = 0;

    title("pendant une recherche de mise à jour, l'heure montrée un instant s'éteint en fondu elle aussi");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(60);
    CHECK(!screen);
    gh_hold = true;
    loop(60);
    touch_seen_asleep = true;
    loop(2);
    CHECK(screen && peeks == 1);
    loop(590);
    fade_calls = 0;
    fade_left = 40;                     /* la descente prend 0,4 s */
    loop(30);
    CHECK(screen && fade_calls > 0);    /* six secondes passées : elle descend, la dalle attend */
    loop(30);
    CHECK(!screen && modem);            /* à zéro : la dalle dort, la recherche continue */
    gh_hold = false;
    loop(60);
    CHECK(!screen && !modem);

    title("écran déjà éteint, le poste éveillé pour chercher une mise à jour : une page oubliée ouverte ne le retient pas");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(40);
    CHECK(!screen && !modem);
    gh_hold = true;
    loop(40);
    CHECK(modem && !screen);
    tel_hold = true;                                        /* le module est rallumé : la page se manifeste */
    gh_hold = false;
    {
        int n = peeks;
        loop(60);
        CHECK(!screen && !modem && peeks == n);             /* la recherche finie, tout se rendort */
    }
    tel_hold = false;

    title("recherche d'une nouvelle version en veille : le module se rallume, le son non, puis tout se rendort");
    reset();
    ask_sleep();
    loop(60);
    CHECK(!modem && !audio);
    gh_hold = true;                    /* majauto.c, au passage entre deux sommeils */
    n = stops;
    loop(6000);                        /* une minute */
    CHECK(modem && !audio && screen && stops <= n + 1);
    gh_hold = false;
    n = stops;
    loop(40);
    CHECK(!modem && stops > n);

    title("la même, écran éteint : il le reste ; un toucher montre l'heure");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    loop(60);
    CHECK(!screen && !modem);
    gh_hold = true;
    n = stops;
    loop(3000);
    CHECK(modem && !screen && !audio && stops <= n + 1);
    touch_seen_asleep = true;
    loop(2);
    CHECK(screen && peeks == 1 && swallows == 1 && modem && !audio && activities == 0);
    loop(300);
    CHECK(screen);
    loop(400);                         /* six secondes d'heure, pas toute la durée de la recherche */
    CHECK(!screen && modem && !audio);
    touch_seen_asleep = true;
    loop(2);
    CHECK(screen && peeks == 2);
    gh_hold = false;
    loop(700);
    CHECK(!screen && !modem);          /* elle a fini : l'écran s'éteint de nouveau */

    title("la même, sans l'option du toucher : l'écran reste éteint");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    loop(60);
    gh_hold = true;
    loop(100);
    touch_seen_asleep = true;
    loop(100);
    CHECK(!screen && peeks == 0 && modem);

    title("recherche en cours, un réveil se prépare : le poste revient tout de suite");
    lp_wanted = false;
    radio = RADIO_PLAYING;
    loop(3);
    CHECK(screen && audio && modem);

    title("arrêt complet pendant une recherche : elle est abandonnée");
    reset();
    gh_hold = true;
    plan_event = EV_TAP;
    plan_stops = 3;
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    loop(5);
    CHECK(gh_cancels == 1 && stops == 3 && screen && audio);

    title("arrêt complet retardé par un transfert : annulé si l'on retouche l'écran");
    reset();
    upd_busy = true;
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    loop(20);
    app_user_activity();
    loop(5);
    upd_busy = false;
    loop(50);
    CHECK(stops == 0 && screen && audio);

    title("temporisateur RTC refusé : pas de Stop sans réveil possible, et le chien de garde tient");
    reset();
    wut_ok = false;
    ask_sleep();
    loop(100);
    CHECK(stops == 0);
    wut_ok = true;
    loop(40);
    CHECK(stops >= 1);

    title("horloges APB4 coupées à la sortie du Stop : rétablies avant de servir l'alarme");
    reset();
    apb4_cut = true;
    ask_sleep();
    alarm_utc = utc + 90 + 40;
    loop(200);
    CHECK(audio && modem);             /* réveillé par l'alarme, malgré les horloges coupées */
    CHECK(utc <= alarm_utc - 80);
    apb4_cut = false;

    title("arrêt complet : le bouton le relance, écran et son rallumés");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    next_event = EV_BUTTON;
    event_after = 7;
    loop(1);                           /* tout l'arrêt se passe dans cet appel */
    CHECK(stops == 1 && screen && audio);
    button = false;

    title("arrêt complet, mode mise à jour lancé : le mode s'arrête avec le poste");
    reset();
    snprintf(upd_key, sizeof upd_key, "12345678");
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    next_event = EV_BUTTON;
    loop(1);
    CHECK(mode_off_calls == 1 && stops == 1);
    button = false;

    title("arrêt complet : l'alarme RTC le relance 90 s avant le réveil");
    reset();
    alarm_utc = utc + 3600;
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    loop(1);
    CHECK(stops > 100 && screen && audio);
    CHECK(alarm_utc - utc <= 110 && alarm_utc - utc >= 60);   /* à temps pour le pré-démarrage */

    title("arrêt complet demandé moins de 90 s avant un réveil : il ne s'endort pas");
    reset();
    alarm_utc = utc + 70;              /* l'alarme RTC est déjà tombée, poste éveillé */
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    loop(1);
    CHECK(stops == 0 && screen && audio);
    CHECK(utc < alarm_utc);

    title("arrêt complet au pire : radio et modem lents à s'arrêter, bouton tenu 12 s");
    reset();
    radio_busy_until = tick + 60000;   /* la radio ne s'arrête pas : attente bornée à 2 s */
    modem_slow_until = tick + 60000;   /* le modem non plus : 3 s */
    button_until = tick + 12000;       /* et le doigt reste sur le bouton : 10 s */
    lp_wanted = true;
    power_request(PLATFORM_LP_OFF);
    next_event = EV_BUTTON;
    event_after = 15;
    loop(1);                           /* aucun « chien de garde non rechargé » ne doit s'afficher */
    CHECK(stops == 1 && screen && audio);
    button = false;
    radio_busy_until = modem_slow_until = 0;

    title("écran éteint, le toucher montre l'heure : six secondes d'heure, puis l'écran s'éteint de nouveau");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    plan_event = EV_TOUCH;
    plan_stops = 3;
    RUN_UNTIL(peeks == 1);             /* s'endort écran éteint ; au troisième Stop, un toucher */
    CHECK(stops == 3 && screen && peeks == 1 && swallows == 1);
    CHECK(!audio && !modem);           /* ni le son ni le modem ne sont rallumés pour si peu */
    CHECK(activities == 0 && radio_on_calls == 0);
    loop(550);                         /* 5,5 s : l'heure est toujours affichée */
    CHECK(stops == 3 && screen && !audio && !modem);
    plan_event = EV_TAP;               /* puis, écran de nouveau éteint, un appui sur le bouton */
    plan_stops = 2;
    RUN_UNTIL(radio_on_calls == 1);
    CHECK(stops == 5 && screen && radio_on_calls == 1 && activities == 1);
    lp_wanted = false;                 /* la radio est allumée : plus de veille voulue */
    loop(3);
    CHECK(audio && modem && stops == 5);

    title("écran éteint : entre deux sommeils, la boucle principale tourne et l'écran reste éteint");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    RUN_UNTIL(stops == 4);
    CHECK(!screen && !audio && !modem && power_screen_asleep());
    CHECK(tick - tick_at_reset >= 3 * 120);   /* 120 ms d'éveil au moins entre deux Stop : app_tick y passe */
    lp_wanted = false;                 /* l'application retire sa demande (réveil qui se prépare, notification) */
    loop(3);
    CHECK(screen && audio && modem && !power_screen_asleep());

    title("écran éteint, heure affichée par un toucher : un second toucher annule la veille");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    plan_event = EV_TOUCH;
    plan_stops = 1;
    RUN_UNTIL(peeks == 1);
    CHECK(stops == 1 && screen && !audio);
    loop(100);
    app_user_activity();               /* le doigt revient sur l'écran, cette fois transmis à l'interface */
    loop(3);
    CHECK(audio && modem);
    loop(1000);                        /* et le poste ne se rendort pas tout seul */
    CHECK(stops == 1 && screen);

    title("écran éteint sans l'option : le toucher ne réveille pas, le bouton rallume la radio");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    next_event = EV_TOUCH;             /* un toucher (ici il traverse quand même le Stop simulé) */
    plan_event = EV_TAP;
    plan_stops = 4;
    RUN_UNTIL(radio_on_calls == 1);
    CHECK(stops == 4 && screen && peeks == 0);
    lp_wanted = false;
    loop(3);
    CHECK(audio && modem);

    title("écran éteint : l'alarme RTC relance le poste 90 s avant le réveil");
    reset();
    alarm_utc = utc + 3600;
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    RUN_UNTIL(stops > 100 && screen);
    CHECK(radio_on_calls == 0 && peeks == 0);
    CHECK(alarm_utc - utc <= 110 && alarm_utc - utc >= 60);
    loop(3);
    CHECK(audio && modem);             /* un réveil muet est le pire défaut : le son est revenu */

    title("écran éteint demandé moins de 90 s avant un réveil : il ne s'endort pas");
    reset();
    alarm_utc = utc + 70;
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    loop(60);
    CHECK(stops == 0 && screen && audio && modem);
    CHECK(utc < alarm_utc);

    title("écran éteint, bouton tenu trois secondes : arrêt complet, sans rallumer la radio");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    plan_event = EV_BUTTON;            /* le doigt reste sur le bouton */
    plan_stops = 2;
    RUN_UNTIL(deep_off_calls == 1);
    CHECK(stops == 2 && radio_on_calls == 0 && !screen);
    loop(1);                           /* l'arrêt complet redemandé : un appui bref le relance ensuite */
    CHECK(stops == 5 && screen && audio && radio_on_calls == 0);

    title("écran éteint : un appui sur le bouton pendant les préparatifs n'est pas perdu");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    button_until = tick + 400;         /* doigt sur le bouton au moment où l'écran s'éteint */
    RUN_UNTIL(radio_on_calls == 1);
    CHECK(stops == 0 && screen);
    lp_wanted = false;
    loop(3);
    CHECK(audio && modem);

    title("écran éteint : bouton enfoncé entre deux sommeils, il est servi sans attendre le réveil suivant");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    RUN_UNTIL(stops == 2);
    button_until = tick + 300;         /* le front est passé pendant que la boucle tournait */
    RUN_UNTIL(radio_on_calls == 1);
    CHECK(stops == 2 && screen && ignore_calls == 1);
    lp_wanted = false;
    loop(3);
    CHECK(audio && modem);

    title("écran éteint : toucher vu entre deux sommeils, l'heure se montre si l'option est mise, sinon rien");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK_TOUCH);
    RUN_UNTIL(stops == 2);
    touch_seen_asleep = true;
    RUN_UNTIL(peeks == 1);
    CHECK(stops == 2 && screen && !audio && !modem && activities == 0);
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    RUN_UNTIL(stops == 2);
    touch_seen_asleep = true;
    RUN_UNTIL(stops == 5);
    CHECK(!screen && peeks == 0 && activities == 0 && radio_on_calls == 0);

    title("écran éteint, puis réglage remis sur « l'heure reste affichée » : l'écran revient");
    reset();
    lp_wanted = true;
    power_request(PLATFORM_LP_DARK);
    RUN_UNTIL(stops == 2);
    CHECK(!screen);
    power_request(PLATFORM_LP_CLOCK);
    RUN_UNTIL(stops == 4);
    CHECK(screen && !audio);           /* veille à l'heure affichée : écran allumé, son coupé */

    title("fréquence des bus : changée par un Stop d'une seconde, poste allumé, puis l'écoute reprend");
    reset();
    mode = APP_RADIO;
    radio = RADIO_PLAYING;
    radio_stops = retimes = 0;
    power_bus_change(170000);
    loop(20);
    CHECK(stops == 0 && radio_stops == 0);      /* l'écran a le temps de l'annoncer */
    RUN_UNTIL(stops == 1);
    CHECK(last_wut == 1 && radio_stops == 1);
    CHECK(bus_real == 170000 && bus_settled == 170000 && retimes == 1);
    CHECK(audio && radio_on_calls == 1);        /* écoute relancée */
    loop(5);
    CHECK(modem && stops == 1);                 /* modem rallumé, et un seul Stop */
    mode = APP_STANDBY;
    radio = RADIO_OFF;

    title("après ce changement, la veille ordinaire dort de nouveau par tranches de 15 s, à la même fréquence");
    reset();
    ask_sleep();
    RUN_UNTIL(stops == 2);
    CHECK(last_wut == 15 && bus_real == 170000 && bus_settled == 170000);
    app_user_activity();
    loop(3);

    title("fréquence des bus : récepteur long à s'arrêter (dix secondes), chien de garde rechargé");
    reset();
    mode = APP_RADIO;
    radio = RADIO_PLAYING;
    radio_stop_ms = 10000;
    power_bus_change(162500);
    RUN_UNTIL(stops == 1);
    CHECK(bus_real == 162500 && audio);
    radio_stop_ms = 300;

    title("fréquence des bus : récepteur qui ne s'arrête pas, rien ne change et l'écoute reprend");
    reset();
    radio_on_calls = 0;
    radio_stop_ms = 1000000;
    power_bus_change(200000);
    RUN_UNTIL(radio_on_calls == 1);
    CHECK(stops == 0 && bus_real == 162500 && bus_chosen == 162500 && audio);
    radio_stop_ms = 300;
    radio_busy_until = 0;

    title("fréquence des bus : refusée pendant une mise à jour, ou si elle n'est pas connue");
    reset();
    upd_busy = true;
    CHECK(!power_bus_change(200000));
    loop(200);
    CHECK(stops == 0 && bus_real == 162500);
    upd_busy = false;
    CHECK(power_bus_change(200000));
    upd_busy = true;                            /* commencée juste après la demande */
    loop(200);
    CHECK(stops == 0 && bus_real == 162500);
    upd_busy = false;
    CHECK(!power_bus_change(123456));
    loop(200);
    CHECK(stops == 0 && bus_real == 162500);

    title("fréquence des bus : temporisateur RTC refusé, pas de Stop, rien ne change");
    reset();
    wut_ok = false;
    power_bus_change(200000);
    loop(200);
    CHECK(stops == 0 && bus_real == 162500 && audio);
    wut_ok = true;
    power_bus_change(200000);
    RUN_UNTIL(bus_real == 200000);
    CHECK(bus_settled == 200000);
    mode = APP_STANDBY;

    CHECK(stops_total > 20 && load_resyncs == stops_total);
    printf(fails ? "\n%d échec(s) sur %d contrôles\n" : "\ntout est bon (%d contrôles)\n", fails ? fails : checks, checks);
    return fails != 0;
}
