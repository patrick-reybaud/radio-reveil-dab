/* Horloge du cœur sur la carte : la charge est le temps que la tâche de repos de FreeRTOS n'a pas eu,
 * compté en cycles du processeur (compteur DWT), fenêtre après fenêtre. La décision est prise dans la
 * tâche des temporisateurs, la plus prioritaire : une tâche de décodage qui sature le processeur ne
 * peut pas l'empêcher d'accélérer. */
#include "cpuclk.h"

#include "FreeRTOS.h"
#include "log.h"
#include "main.h"
#include "task.h"
#include "timers.h"

/* Deux passages de la tâche de repos séparés de moins que cela : elle n'a pas été interrompue, ou à
 * peine (le battement de FreeRTOS). Au-delà, une tâche ou une interruption a pris le temps. */
#define IDLE_GAP_CYCLES 2000u

static cpugov_t gov;
static volatile cpugov_mode_t mode = CPUGOV_AUTO;
static volatile uint8_t load_now, load_max;
static volatile uint32_t idle_cycles;
static volatile bool touched;
/* Un mode Stop vient de finir (power.c). Le compteur de cycles a pu continuer de tourner pendant ce
 * sommeil (les horloges de débogage y restent actives) sans que la tâche de repos tourne : la
 * fenêtre en cours paraîtrait saturée, et le cœur passerait à 400 MHz à chaque veille. */
static volatile bool slept;
static uint32_t idle_last, win_cycles, win_idle;

void vApplicationIdleHook(void)
{
    uint32_t now = DWT->CYCCNT, d = now - idle_last;
    idle_last = now;
    if (d < IDLE_GAP_CYCLES)
        idle_cycles += d;
}

static void window(TimerHandle_t t)
{
    (void)t;
    uint32_t c = DWT->CYCCNT, i = idle_cycles;
    uint32_t dc = c - win_cycles, di = i - win_idle;
    win_cycles = c;
    win_idle = i;
    if (slept || !dc) {
        slept = false;      /* fenêtre à cheval sur un sommeil : ni mesure, ni décision */
        return;
    }
    uint8_t load = di >= dc ? 0 : (uint8_t)(100u - (uint32_t)((uint64_t)di * 100u / dc));
    load_now = load;
    if (load > load_max)
        load_max = load;
    bool touch = touched;
    touched = false;
    uint16_t boosts = gov.boosts, want = cpugov_step(&gov, mode, load, touch);
    if (want != system_cpu_mhz()) {
        system_cpu_mhz_set(want);
        /* Seules les accélérations demandées par la charge sont notées : ce sont elles qui disent
         * si 200 MHz suffisent à l'écoute */
        if (gov.boosts != boosts)
            LOG("cpu", "charge %u %% à %lu MHz : cœur à %lu MHz", load, (unsigned long)(system_bus_khz() / 1000u),
                (unsigned long)(system_core_khz() / 1000u));
    }
}

void cpuclk_touch(void)
{
    touched = true;
}

void cpuclk_slept(void)
{
    slept = true;
}

void cpuclk_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    cpugov_init(&gov);
    gov.mhz = (uint16_t)system_cpu_mhz();
    win_cycles = idle_last = DWT->CYCCNT;
    TimerHandle_t t = xTimerCreate("cpu", pdMS_TO_TICKS(CPUGOV_PERIOD_MS), pdTRUE, NULL, window);
    if (t)
        xTimerStart(t, 0);
}

void cpuclk_mode(cpugov_mode_t m)
{
    mode = m;
}

void cpuclk_get(cpuclk_info_t *info, bool reset_max)
{
    info->mhz = (uint16_t)system_cpu_mhz();
    info->load = load_now;
    info->load_max = load_max;
    info->boosts = gov.boosts > 255 ? 255 : (uint8_t)gov.boosts;
    info->mode = mode;
    if (reset_max)
        load_max = load_now;
}
