/* Radio-réveil DAB+ — point d'entrée du Cortex-M7 */
#include "main.h"

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "display.h"
#include "log.h"
#include "lvgl.h"
#include "stm32h747i_discovery_sdram.h"
#include "task.h"
#include "app.h"
#include "audio_out.h"
#include "btaudio.h"
#include "btlink.h"
#include "cpuclk.h"
#include "ethphy.h"
#include "fw_stage.h"
#include "fwupdate.h"
#include "input.h"
#include "journal.h"
#include "majauto.h"
#include "platform.h"
#include "power.h"
#include "radio.h"
#include "rpplayer.h"
#include "settings.h"
#include "shell.h"
#include "sons.h"
#include "stations.h"
#include "ui.h"

void clock_rtc_init(void);

static void MPU_Config(void);
static void SystemClock_Config(void);

/* Après un mode Stop (power.c) : HSE et PLL1 à relancer */
void system_clock_restore(void)
{
    SystemClock_Config();
}
static void init_sections(void);
static void main_task(void *arg);

/* ---------------------------------------------------------------- fréquence des bus, à l'essai */

/* PLL1 = 25 MHz / 5 × N / 2, et les bus tournent à la moitié de PLL1 : N × 1,25 MHz. D'origine
 * N = 160 : bus AHB à 200 MHz, en plein dans le multiplex DAB+ 8C (198,6 à 200,1 MHz), APB et SDRAM à
 * 100 MHz. Les réglages d'essai mettent ces horloges et leurs harmoniques hors de la bande III (174 à
 * 240 MHz) :
 *   N = 136 : bus 170 MHz, APB et SDRAM 85 MHz     → 170, 255, 340 MHz ;
 *   N = 132 : bus 165 MHz, APB et SDRAM 82,5 MHz   → 165, 247,5, 330 MHz ;
 *   N = 130 : bus 162,5 MHz, APB et SDRAM 81,25 MHz → 162,5, 243,75, 325 MHz.
 * Plus haut que 200 MHz, la puce ne sait pas avec l'alimentation de cette carte ; plus bas que 161,
 * le triple de l'horloge des APB retombe dans la bande. Et un témoin, N = 158 : bus à 197,5 MHz,
 * exprès dans le multiplex 8B (196,9 à 198,4 MHz). Si 8B se dégrade avec lui, c'est bien l'horloge
 * des bus qui brouille le tuner.
 *
 * Le réglage demandé est gardé dans une mémoire que le redémarrage n'efface pas, pas en flash : une
 * coupure de courant ramène toujours 200 MHz. Boîtier fermé, rien d'autre ne rattrape un réglage
 * avec lequel le poste ne tiendrait pas : trois démarrages de suite sans dix minutes de marche, et
 * il est abandonné. */
#define BUS_MAGIC 0x42555331u           /* « BUS1 » */
#define BUS_N_ORIGIN 160u
#define BUS_BOOTS_MAX 3u
#define BUS_HEALTHY_MS 600000u
static struct {
    uint32_t magic;
    uint16_t n, boots;
    uint32_t check;
} bus_try __attribute__((section(".journal_noinit.bus")));
static const uint16_t bus_ns[] = {160, 158, 136, 132, 130};
static uint16_t pll_n = BUS_N_ORIGIN, bus_gave_up_n;

static uint32_t bus_check(uint16_t n)
{
    return BUS_MAGIC ^ ((uint32_t)n << 16 | n) ^ 0x00FF5A5Au;
}

static bool bus_n_allowed(uint32_t n)
{
    for (unsigned i = 0; i < sizeof bus_ns / sizeof bus_ns[0]; i++)
        if (bus_ns[i] == n)
            return true;
    return false;
}

/* Au démarrage seulement, avant de régler les horloges */
static void bus_boot(void)
{
    /* Mise sous tension : le réglage d'essai ne vaut plus, même si la mémoire a gardé son contenu le
     * temps d'une coupure brève. C'est le recours quand l'écran ne permet plus de le défaire :
     * débrancher le poste. (La cause du démarrage n'est effacée que plus tard, par power_init.) */
    if (RCC->RSR & (RCC_RSR_PORRSTF | RCC_RSR_BORRSTF)) {
        bus_try.magic = 0;
        return;
    }
    if (bus_try.magic != BUS_MAGIC || bus_try.check != bus_check(bus_try.n) || !bus_n_allowed(bus_try.n)) {
        bus_try.magic = 0;              /* mise sous tension, ou rien de demandé : 200 MHz */
        return;
    }
    if (bus_try.n == BUS_N_ORIGIN)
        return;
    if (bus_try.boots >= BUS_BOOTS_MAX) {
        bus_gave_up_n = bus_try.n;
        bus_try.magic = 0;
        return;
    }
    bus_try.boots++;
    pll_n = bus_try.n;
}

uint32_t system_bus_khz(void)
{
    return pll_n * 1250u;
}

uint32_t system_bus_abandoned_khz(void)
{
    return bus_gave_up_n * 1250u;
}

bool system_bus_allowed(uint32_t khz)
{
    return khz % 1250u == 0 && bus_n_allowed(khz / 1250u);
}

void system_bus_request(uint32_t khz)
{
    if (!system_bus_allowed(khz))
        return;
    bus_try.n = (uint16_t)(khz / 1250u);
    bus_try.boots = 0;
    bus_try.check = bus_check(bus_try.n);
    bus_try.magic = BUS_MAGIC;
}

/* Carte d'identité de l'image, à une position fixe (script de lien) : le chargeur de démarrage
 * et le modem y reconnaissent un micrologiciel de la radio (fw_stage.h). */
const fw_info_t fw_info __attribute__((section(".fw_info"), used)) = {FW_INFO_MAGIC, FW_VERSION, __DATE__ " " __TIME__};

int main(void)
{
    /* L'application est logée derrière le chargeur de démarrage : sa table des vecteurs n'est
     * pas au début de la flash, où SystemInit() vient de pointer. */
    extern const uint32_t g_pfnVectors[];
    SCB->VTOR = (uint32_t)g_pfnVectors;
    init_sections();
    journal_early_init();   /* avant la première trace : reprend celles d'avant le redémarrage */
    bus_boot();             /* fréquence des bus à l'essai : avant de régler les horloges */
    MPU_Config();
    SCB_EnableICache();
    SCB_EnableDCache();

    HAL_Init();
    SystemClock_Config();

    /* Le M4 est désactivé par option (BCM4 = 0) : il reste à l'arrêt, son domaine D2
     * peut passer en veille. On ne le démarre pas. */

    log_init();
    printf("\n\n");
    LOG("main", "démarrage : radio " FW_VERSION " (" __DATE__ " " __TIME__ "), cœur %lu MHz, bus %lu MHz",
        (unsigned long)(SystemCoreClock / 1000000), (unsigned long)(HAL_RCC_GetHCLKFreq() / 1000000));
    if (pll_n != BUS_N_ORIGIN)
        LOGW("main", "fréquence des bus à l'essai : %lu,%lu MHz au lieu de 200 (démarrage n° %u de l'essai)",
             (unsigned long)(system_bus_khz() / 1000u), (unsigned long)(system_bus_khz() % 1000u / 100u), bus_try.boots);
    if (bus_gave_up_n)
        LOGE("main", "fréquence des bus %lu,%lu MHz abandonnée : %u démarrages de suite sans dix minutes de marche. Retour à 200 MHz",
             (unsigned long)(system_bus_abandoned_khz() / 1000u), (unsigned long)(system_bus_abandoned_khz() % 1000u / 100u),
             (unsigned)BUS_BOOTS_MAX);

    /* 16 Ko : LVGL, toute l'interface, la console et l'entrée en veille passent par cette pile.
     * Mesuré le 18/12/2026 avec 8 Ko : 2,2 Ko de marge après quelques écrans et un arrêt complet,
     * sans diaporama. Le tas en a la place (186 Ko libres au démarrage, 125 pour le décodeur). */
    xTaskCreate(main_task, "main", 4096, NULL, 3, NULL);
    vTaskStartScheduler();
    Error_Handler();
}

/* Mesures de réactivité de l'interface (commande « perf ») */
volatile uint32_t perf_loop_max_ms, perf_lvgl_max_ms, perf_loops;

/* Tâche principale : initialisation, puis boucle de l'interface (seule tâche à utiliser LVGL) */
static void main_task(void *arg)
{
    (void)arg;
    BSP_LED_Init(LED1);
    if (BSP_SDRAM_Init(0) != BSP_ERROR_NONE)
        LOGE("main", "SDRAM : erreur");
    if (pll_n != BUS_N_ORIGIN) {
        /* Rafraîchissement de la SDRAM : ses 4096 lignes en 64 ms, soit une ligne toutes les 15,6 µs,
         * comptées en périodes de son horloge (celle des bus, divisée par deux). Le pilote de la
         * carte le règle pour 100 MHz : à une horloge plus lente, il serait trop lent d'autant. Ses
         * autres délais, comptés en périodes eux aussi, ne font que s'allonger. */
        uint32_t sdclk_khz = system_bus_khz() / 2u;
        if (HAL_SDRAM_ProgramRefreshRate(&hsdram[0], sdclk_khz * 15625u / 1000000u - 20u) != HAL_OK)
            LOGE("main", "SDRAM : rafraîchissement non réglé");
    }
    clock_rtc_init();
    power_init();
    ethphy_sleep();     /* le circuit Ethernet de la carte ne sert pas : en sommeil, son horloge de 50 MHz avec lui */
    /* Audio avant le tactile : le WM8994 et le FT6x06 partagent le bus I2C4 */
    audio_out_init();
    if (!display_init())
        LOGE("main", "écran : erreur");
    lv_init();
    display_lvgl_init();

    replay_init();   /* avant la radio, qui l'arrête quand elle change de station */
    app_init();      /* charge réglages et stations */
    cpuclk_init();
    platform_cpu_fast(settings_get()->cpu_fast != 0);
    radio_init();
    ui_init();
    input_init();
    shell_init();
    btaudio_init();
    fwupdate_init();   /* avant la tâche de liaison : une version à l'essai doit le savoir d'emblée */
    sons_init();       /* sons de l'utilisateur, rangés dans la même flash externe */
    journal_start();   /* le journal aussi : sa tâche range en flash ce qui s'est écrit jusqu'ici */
    btlink_init();
    LOG("main", "prêt, %d stations, tas libre %u", stations_count(), (unsigned)xPortGetFreeHeapSize());

    TickType_t next_tick = xTaskGetTickCount(), next_input = next_tick;
    TickType_t last_loop = xTaskGetTickCount();
    for (;;) {
        TickType_t t0 = xTaskGetTickCount();
        if (t0 - last_loop > perf_loop_max_ms)
            perf_loop_max_ms = t0 - last_loop;
        last_loop = t0;
        perf_loops++;
        uint32_t wait = lv_timer_handler();
        TickType_t now = xTaskGetTickCount();
        if (now - t0 > perf_lvgl_max_ms)
            perf_lvgl_max_ms = now - t0;
        if (now - next_input < 0x80000000u) {
            next_input = now + pdMS_TO_TICKS(20);
            input_poll();
        }
        if (now - next_tick < 0x80000000u) {
            next_tick = now + pdMS_TO_TICKS(50);
            app_tick();
            majauto_tick();
            ui_tick();
            shell_poll();
            fwupdate_defer(app_restart_unwelcome());
            fwupdate_ui_alive();
            platform_amp_poll();
            power_kick();
            if (bus_try.magic == BUS_MAGIC && bus_try.boots && now > pdMS_TO_TICKS(BUS_HEALTHY_MS)) {
                bus_try.boots = 0;
                LOG("main", "fréquence des bus à l'essai : dix minutes de marche, elle est gardée");
            }
        }
        power_poll();
        /* Plus de voyant qui clignote chaque seconde : boîtier fermé, personne ne le voit, et c'est
         * un courant de moins qui bat sur l'alimentation. LED1 reste éteinte. */
        vTaskDelay(pdMS_TO_TICKS(wait < 2 ? 2 : wait > 10 ? 10 : wait));
    }
}

/* Copie du code ITCM et des données DTCM (le startup ne gère que .data/.bss) */
static void init_sections(void)
{
    extern uint32_t _siitcm, _sitcm, _eitcm, _sidtcm, _sdtcm, _edtcm, _sdtcm_bss, _edtcm_bss;
    memcpy(&_sitcm, &_siitcm, (size_t)((char *)&_eitcm - (char *)&_sitcm));
    memcpy(&_sdtcm, &_sidtcm, (size_t)((char *)&_edtcm - (char *)&_sdtcm));
    memset(&_sdtcm_bss, 0, (size_t)((char *)&_edtcm_bss - (char *)&_sdtcm_bss));
}

/* PLL1 à 400 MHz : le maximum en alimentation SMPS directe (la carte Discovery est câblée ainsi,
 * le 480 MHz exige le mode VOS0 réservé à l'alimentation LDO).
 *
 * Le cœur n'en prend que la moitié tant que la charge le permet (cpuclk.c). Les deux réglages
 * donnent les mêmes horloges aux bus, donc à tous les périphériques :
 *   cœur 200 MHz : PLL1 / 2 (D1CPRE) puis bus AHB / 1 (HPRE)  → AHB 200 MHz, APB 100 MHz ;
 *   cœur 400 MHz : PLL1 / 1 (D1CPRE) puis bus AHB / 2 (HPRE)  → AHB 200 MHz, APB 100 MHz.
 * SDRAM, QSPI, liaison SPI, console, I2C, temporisateurs : rien n'est à recalculer. */
static uint32_t cpu_mhz = 200;

uint32_t system_cpu_mhz(void)
{
    return cpu_mhz;
}

uint32_t system_core_khz(void)
{
    return cpu_mhz == 400 ? system_bus_khz() * 2u : system_bus_khz();
}

/* Attente entre deux écritures des diviseurs : chacune prend effet jusqu'à 16 périodes de l'horloge
 * APB plus tard (0,32 µs à 50 MHz). 300 tours font plusieurs microsecondes aux deux vitesses. */
static void prescaler_settle(void)
{
    for (volatile uint32_t i = 0; i < 300u; i++) {
    }
}

/* Changement en marche, en deux temps, pour que le bus AHB ne dépasse jamais 200 MHz : il passe un
 * instant par 100 MHz. Interruptions masquées une dizaine de microsecondes. */
void system_cpu_mhz_set(uint32_t mhz)
{
    mhz = mhz >= 400 ? 400 : 200;
    if (mhz == cpu_mhz)
        return;
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (mhz == 400) {
        MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_HPRE, RCC_D1CFGR_HPRE_DIV2);        /* AHB 100 MHz */
        prescaler_settle();
        MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_D1CPRE, RCC_D1CFGR_D1CPRE_DIV1);    /* cœur 400, AHB 200 */
    } else {
        MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_D1CPRE, RCC_D1CFGR_D1CPRE_DIV2);    /* cœur 200, AHB 100 */
        prescaler_settle();
        MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_HPRE, RCC_D1CFGR_HPRE_DIV1);        /* AHB 200 MHz */
    }
    prescaler_settle();
    cpu_mhz = mhz;
    SystemCoreClock = system_core_khz() * 1000u;
    /* Le battement de FreeRTOS compte les cycles du cœur */
    SysTick->LOAD = SystemCoreClock / configTICK_RATE_HZ - 1u;
    SysTick->VAL = 0;
    __set_PRIMASK(primask);
}

static void SystemClock_Config(void)
{
    RCC_ClkInitTypeDef clk = {0};
    RCC_OscInitTypeDef osc = {0};

    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {
    }

    /* LSE pour le RTC : l'accès au domaine de sauvegarde doit être ouvert */
    HAL_PWR_EnableBkUpAccess();
    __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_MEDIUMHIGH);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE | RCC_OSCILLATORTYPE_LSE;
    osc.HSEState = RCC_HSE_ON;
    osc.LSEState = RCC_LSE_ON;
    osc.HSIState = RCC_HSI_OFF;
    osc.CSIState = RCC_CSI_OFF;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = 5;
    osc.PLL.PLLN = pll_n;       /* 160 d'origine : PLL1 à 400 MHz, bus à 200 (voir « fréquence des bus ») */
    osc.PLL.PLLFRACN = 0;
    osc.PLL.PLLP = 2;
    osc.PLL.PLLR = 2;
    osc.PLL.PLLQ = 4;
    osc.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
    osc.PLL.PLLRGE = RCC_PLL1VCIRANGE_2;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();

    clk.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_D1PCLK1 | RCC_CLOCKTYPE_PCLK1 |
                    RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_D3PCLK1;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.SYSCLKDivider = cpu_mhz == 400 ? RCC_SYSCLK_DIV1 : RCC_SYSCLK_DIV2;
    clk.AHBCLKDivider = cpu_mhz == 400 ? RCC_HCLK_DIV2 : RCC_HCLK_DIV1;
    clk.APB3CLKDivider = RCC_APB3_DIV2;
    clk.APB1CLKDivider = RCC_APB1_DIV2;
    clk.APB2CLKDivider = RCC_APB2_DIV2;
    clk.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) != HAL_OK)
        Error_Handler();

    /* Cellule de compensation des E/S (FMC, QSPI à haute fréquence) */
    __HAL_RCC_CSI_ENABLE();
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    HAL_EnableCompensationCell();
}

static void mpu_region(uint32_t n, uint32_t base, uint32_t size, uint32_t access, uint32_t tex, uint32_t cacheable,
                       uint32_t bufferable, uint32_t shareable, uint32_t xn, uint32_t srd)
{
    MPU_Region_InitTypeDef r = {0};
    r.Enable = MPU_REGION_ENABLE;
    r.Number = n;
    r.BaseAddress = base;
    r.Size = size;
    r.AccessPermission = access;
    r.TypeExtField = tex;
    r.IsCacheable = cacheable;
    r.IsBufferable = bufferable;
    r.IsShareable = shareable;
    r.DisableExec = xn;
    r.SubRegionDisable = srd;
    HAL_MPU_ConfigRegion(&r);
}

static void MPU_Config(void)
{
    HAL_MPU_Disable();
    /* Fond : tout l'espace interdit et non cachable, sauf les sous-régions basses (mémoires internes) */
    mpu_region(MPU_REGION_NUMBER0, 0x00000000, MPU_REGION_SIZE_4GB, MPU_REGION_NO_ACCESS, MPU_TEX_LEVEL0,
               MPU_ACCESS_NOT_CACHEABLE, MPU_ACCESS_NOT_BUFFERABLE, MPU_ACCESS_SHAREABLE,
               MPU_INSTRUCTION_ACCESS_DISABLE, 0x87);
    /* SDRAM : write-through (lue par LTDC/DMA2D sans maintenance de cache en écriture) */
    mpu_region(MPU_REGION_NUMBER1, 0xD0000000, MPU_REGION_SIZE_32MB, MPU_REGION_FULL_ACCESS, MPU_TEX_LEVEL0,
               MPU_ACCESS_CACHEABLE, MPU_ACCESS_NOT_BUFFERABLE, MPU_ACCESS_NOT_SHAREABLE,
               MPU_INSTRUCTION_ACCESS_DISABLE, 0x00);
    /* SRAM D2 (tampons DMA) : normale non cachable */
    mpu_region(MPU_REGION_NUMBER2, 0x30000000, MPU_REGION_SIZE_512KB, MPU_REGION_FULL_ACCESS, MPU_TEX_LEVEL1,
               MPU_ACCESS_NOT_CACHEABLE, MPU_ACCESS_NOT_BUFFERABLE, MPU_ACCESS_NOT_SHAREABLE,
               MPU_INSTRUCTION_ACCESS_DISABLE, 0x00);
    /* QSPI mappé en mémoire : lecture seule cachable */
    mpu_region(MPU_REGION_NUMBER3, 0x90000000, MPU_REGION_SIZE_128MB, MPU_REGION_FULL_ACCESS, MPU_TEX_LEVEL0,
               MPU_ACCESS_CACHEABLE, MPU_ACCESS_NOT_BUFFERABLE, MPU_ACCESS_NOT_SHAREABLE,
               MPU_INSTRUCTION_ACCESS_ENABLE, 0x00);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

/* Mémoire des tâches internes de FreeRTOS (allocation statique activée) */
void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack, uint32_t *size)
{
    static StaticTask_t idle_tcb;
    static StackType_t idle_stack[configMINIMAL_STACK_SIZE];
    *tcb = &idle_tcb;
    *stack = idle_stack;
    *size = configMINIMAL_STACK_SIZE;
}

void vApplicationGetTimerTaskMemory(StaticTask_t **tcb, StackType_t **stack, uint32_t *size)
{
    static StaticTask_t timer_tcb;
    static StackType_t timer_stack[configTIMER_TASK_STACK_DEPTH];
    *tcb = &timer_tcb;
    *stack = timer_stack;
    *size = configTIMER_TASK_STACK_DEPTH;
}

/* Erreur sans issue (pile débordée, tas épuisé, assertion, faute) : le message est déjà sur la
 * console et dans le tampon du journal, qui survit au redémarrage (storage/journal.h) : il sera en
 * flash, donc lisible par la page de configuration, dès que le poste sera reparti. On redémarre. Attendre le chien de garde laissait l'écran figé 32 s ; un redémarrage
 * immédiat rattrape un réveil imminent (app.c) et compte pour un essai d'une version nouvelle. */
void Error_Handler(void)
{
    __disable_irq();
    BSP_LED_Init(LED3);
    BSP_LED_On(LED3);
    for (volatile uint32_t i = 0; i < 20000000u; i++) {
    }    /* laisse la console se vider et la LED se voir */
    NVIC_SystemReset();
    for (;;) {
    }
}

void rtos_assert_failed(const char *file, int line)
{
    LOGE("faute", "assertion fausse : %s ligne %d", file, line);
    Error_Handler();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    LOGE("faute", "débordement de pile : tâche %s", name);
    Error_Handler();
}

void vApplicationMallocFailedHook(void)
{
    LOGE("faute", "tas FreeRTOS épuisé");
    Error_Handler();
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    LOGE("faute", "assertion de la HAL : %s ligne %lu", file, (unsigned long)line);
}
#endif
