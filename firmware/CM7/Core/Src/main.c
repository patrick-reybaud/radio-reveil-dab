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
#include "fw_stage.h"
#include "fwupdate.h"
#include "input.h"
#include "power.h"
#include "radio.h"
#include "rpplayer.h"
#include "shell.h"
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
    MPU_Config();
    SCB_EnableICache();
    SCB_EnableDCache();

    HAL_Init();
    SystemClock_Config();

    /* Le M4 est désactivé par option (BCM4 = 0) : il reste à l'arrêt, son domaine D2
     * peut passer en veille. On ne le démarre pas. */

    log_init();
    printf("\n\nRadio-réveil " FW_VERSION " (" __DATE__ " " __TIME__ "), SYSCLK %lu MHz\n",
           (unsigned long)(HAL_RCC_GetSysClockFreq() / 1000000));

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
        LOG("main", "SDRAM : erreur");
    clock_rtc_init();
    power_init();
    /* Audio avant le tactile : le WM8994 et le FT6x06 partagent le bus I2C4 */
    audio_out_init();
    if (!display_init())
        LOG("main", "écran : erreur");
    lv_init();
    display_lvgl_init();

    replay_init();   /* avant la radio, qui l'arrête quand elle change de station */
    app_init();      /* charge réglages et stations */
    radio_init();
    ui_init();
    input_init();
    shell_init();
    btaudio_init();
    fwupdate_init();   /* avant la tâche de liaison : une version à l'essai doit le savoir d'emblée */
    btlink_init();
    LOG("main", "prêt, %d stations, tas libre %u", stations_count(), (unsigned)xPortGetFreeHeapSize());

    TickType_t next_tick = xTaskGetTickCount(), next_input = next_tick, led = next_tick;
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
            ui_tick();
            shell_poll();
            fwupdate_ui_alive();
            platform_amp_poll();
            power_kick();
        }
        power_poll();
        if (now - led > pdMS_TO_TICKS(1000)) {
            led = now;
            BSP_LED_Toggle(LED1);
        }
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

/* 400 MHz : le maximum en alimentation SMPS directe (la carte Discovery est câblée ainsi,
 * le 480 MHz exige le mode VOS0 réservé à l'alimentation LDO). */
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
    osc.PLL.PLLN = 160;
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
    clk.SYSCLKDivider = RCC_SYSCLK_DIV1;
    clk.AHBCLKDivider = RCC_HCLK_DIV2;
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
 * console, on redémarre. Attendre le chien de garde laissait l'écran figé 32 s ; un redémarrage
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
    printf("ASSERT %s:%d\n", file, line);
    Error_Handler();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    printf("Débordement de pile : %s\n", name);
    Error_Handler();
}

void vApplicationMallocFailedHook(void)
{
    printf("Tas FreeRTOS épuisé\n");
    Error_Handler();
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    printf("HAL assert %s:%lu\n", file, (unsigned long)line);
}
#endif
