/* Juste ce que power.c utilise : les registres sont des variables, le mode Stop appelle l'essai */
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { HAL_OK, HAL_ERROR } HAL_StatusTypeDef;

typedef struct { uint32_t CPUCR; } PWR_TypeDef;
typedef struct { uint32_t IMR1, IMR2, PR1; } EXTI_TypeDef;
typedef struct { uint32_t CR; } DBGMCU_TypeDef;
typedef struct { uint32_t RSR, APB4ENR, BDCR; } RCC_TypeDef;
typedef struct { uint32_t ISR, CR, TR, DR, SSR; } RTC_TypeDef;
typedef struct { uint32_t CTRL; } SysTick_TypeDef;
typedef struct { uint32_t IDR; } GPIO_TypeDef;
extern PWR_TypeDef pwr; extern EXTI_TypeDef exti; extern DBGMCU_TypeDef dbgmcu; extern RCC_TypeDef rcc;
extern RTC_TypeDef rtc; extern SysTick_TypeDef systick; extern GPIO_TypeDef gpio_c, gpio_k;
#define PWR (&pwr)
#define EXTI_D1 (&exti)
#define DBGMCU (&dbgmcu)
#define RCC (&rcc)
#define RTC (&rtc)
#define SysTick (&systick)
#define GPIOC (&gpio_c)
#define GPIOK (&gpio_k)
enum { PWR_CPUCR_SBF = 1, PWR_CPUCR_SBF_D1 = 2, PWR_CPUCR_CSSF = 4, PWR_WAKEUP_PIN4 = 8, PWR_WAKEUP_FLAG_ALL = 0x3F,
       EXTI_IMR2_IM55_Pos = 23, DBGMCU_CR_DBG_CKD1EN = 1, DBGMCU_CR_DBG_CKD3EN = 2,
       RCC_RSR_IWDG1RSTF = 1, RCC_RSR_SFT1RSTF = 2, RCC_RSR_PORRSTF = 4, RCC_RSR_PINRSTF = 8, RCC_RSR_BORRSTF = 16,
       RCC_RSR_LPWR1RSTF = 32, RCC_RSR_RMVF = 64, RCC_APB4ENR_RTCAPBEN = 0x10000, RCC_APB4ENR_I2C4EN = 0x80,
       SysTick_CTRL_ENABLE_Msk = 1 };
#define __HAL_RCC_RTC_CLK_ENABLE() (rcc.APB4ENR |= RCC_APB4ENR_RTCAPBEN)
#define __HAL_RCC_I2C4_CLK_ENABLE() (rcc.APB4ENR |= RCC_APB4ENR_I2C4EN)
#define __HAL_RCC_GPIOK_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOC_CLK_ENABLE() ((void)0)
static inline void HAL_PWREx_DisableWakeUpPin(uint32_t p) { (void)p; }
#define __HAL_PWR_CLEAR_WAKEUPFLAG(f) ((void)0)
static inline void HAL_DBGMCU_EnableDBGStopMode(void) {}
static inline void HAL_DBGMCU_EnableDBGStandbyMode(void) {}

typedef struct { int id; } IWDG_TypeDef;
extern IWDG_TypeDef iwdg1;
#define IWDG1 (&iwdg1)
typedef struct { uint32_t Prescaler, Reload, Window; } IWDG_InitTypeDef;
typedef struct { IWDG_TypeDef *Instance; IWDG_InitTypeDef Init; } IWDG_HandleTypeDef;
enum { IWDG_PRESCALER_256 = 6, IWDG_WINDOW_DISABLE = 4095 };
static inline HAL_StatusTypeDef HAL_IWDG_Init(IWDG_HandleTypeDef *h) { (void)h; return HAL_OK; }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h);

typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
enum { GPIO_PIN_2 = 4, GPIO_PIN_3 = 8, GPIO_PIN_4 = 16, GPIO_PIN_5 = 32, GPIO_PIN_6 = 64, GPIO_PIN_7 = 128, GPIO_PIN_13 = 0x2000,
       GPIO_MODE_IT_FALLING = 1, GPIO_MODE_IT_RISING = 2, GPIO_PULLUP = 1, GPIO_NOPULL = 0 };
static inline void HAL_GPIO_Init(GPIO_TypeDef *g, GPIO_InitTypeDef *i) { (void)g; (void)i; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin);
extern uint32_t exti_pending;
#define __HAL_GPIO_EXTI_GET_IT(pins) (exti_pending & (pins))
#define __HAL_GPIO_EXTI_CLEAR_IT(pins) (exti_pending &= ~(uint32_t)(pins))

typedef enum { EXTI2_IRQn, EXTI3_IRQn, EXTI4_IRQn, EXTI9_5_IRQn, EXTI15_10_IRQn, RTC_WKUP_IRQn, RTC_Alarm_IRQn } IRQn_Type;
static inline void HAL_NVIC_SetPriority(IRQn_Type i, int p, int s) { (void)i; (void)p; (void)s; }
static inline void HAL_NVIC_EnableIRQ(IRQn_Type i) { (void)i; }
static inline void HAL_NVIC_DisableIRQ(IRQn_Type i) { (void)i; }
static inline void NVIC_ClearPendingIRQ(IRQn_Type i) { (void)i; }
#define __disable_irq() ((void)0)
void host_enable_irq(void);   /* les interruptions en attente sont servies ici, comme sur la carte */
#define __enable_irq() host_enable_irq()

typedef struct { int id; } RTC_HandleTypeDef;
typedef struct { uint8_t Hours, Minutes, Seconds; } RTC_TimeTypeDef;
typedef struct { RTC_TimeTypeDef AlarmTime; uint32_t AlarmMask, AlarmSubSecondMask, AlarmDateWeekDaySel; uint8_t AlarmDateWeekDay; uint32_t Alarm; } RTC_AlarmTypeDef;
enum { RTC_FLAG_WUTF, RTC_WAKEUPCLOCK_CK_SPRE_16BITS, RTC_ALARM_A, RTC_ALARMMASK_NONE, RTC_ALARMSUBSECONDMASK_ALL,
       RTC_ALARMDATEWEEKDAYSEL_WEEKDAY, RTC_FORMAT_BIN };
static inline void HAL_RTCEx_DeactivateWakeUpTimer(RTC_HandleTypeDef *h) { (void)h; }
#define __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(h, f) ((void)0)
#define __HAL_RTC_WAKEUPTIMER_EXTI_CLEAR_FLAG() ((void)0)
HAL_StatusTypeDef HAL_RTCEx_SetWakeUpTimer_IT(RTC_HandleTypeDef *h, uint32_t n, uint32_t clk);
static inline void HAL_RTC_DeactivateAlarm(RTC_HandleTypeDef *h, uint32_t a) { (void)h; (void)a; }
static inline void HAL_RTC_SetAlarm_IT(RTC_HandleTypeDef *h, RTC_AlarmTypeDef *a, uint32_t f) { (void)h; (void)a; (void)f; }
void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *h);
void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *h);
static inline void HAL_RTCEx_WakeUpTimerIRQHandler(RTC_HandleTypeDef *h) { HAL_RTCEx_WakeUpTimerEventCallback(h); }
static inline void HAL_RTC_AlarmIRQHandler(RTC_HandleTypeDef *h) { HAL_RTC_AlarmAEventCallback(h); }

static inline void HAL_SuspendTick(void) {}
static inline void HAL_ResumeTick(void) {}
void HAL_Delay(uint32_t ms);
enum { PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI, PWR_D1_DOMAIN };
void HAL_PWREx_EnterSTOPMode(uint32_t r, uint32_t e, uint32_t d);

typedef struct { uint32_t CommandMode, CommandTarget, AutoRefreshNumber; } FMC_SDRAM_CommandTypeDef;
typedef struct { int id; } SDRAM_HandleTypeDef;
enum { FMC_SDRAM_CMD_TARGET_BANK2, FMC_SDRAM_CMD_SELFREFRESH_MODE, FMC_SDRAM_CMD_NORMAL_MODE };
static inline void HAL_SDRAM_SendCommand(SDRAM_HandleTypeDef *h, FMC_SDRAM_CommandTypeDef *c, uint32_t t) { (void)h; (void)c; (void)t; }
