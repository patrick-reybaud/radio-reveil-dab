/* Juste ce que btlink.c utilise : les registres sont des variables, le SPI appelle le modem simulé */
#pragma once
#include <stdint.h>
typedef enum { HAL_OK, HAL_ERROR } HAL_StatusTypeDef;
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
typedef struct { int id; } GPIO_TypeDef;
extern GPIO_TypeDef gpio_f, gpio_j, gpio_k;
#define GPIOF (&gpio_f)
#define GPIOJ (&gpio_j)
#define GPIOK (&gpio_k)
enum { GPIO_PIN_0 = 1, GPIO_PIN_1 = 2, GPIO_PIN_8 = 0x100, GPIO_PIN_10 = 0x400, GPIO_PIN_11 = 0x800 };
typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
enum { GPIO_MODE_OUTPUT_PP, GPIO_MODE_OUTPUT_OD, GPIO_MODE_AF_PP, GPIO_MODE_ANALOG, GPIO_NOPULL, GPIO_PULLUP,
       GPIO_SPEED_FREQ_LOW, GPIO_SPEED_FREQ_MEDIUM, GPIO_AF5_SPI5, GPIO_AF1_TIM1, GPIO_AF9_TIM13 };
void HAL_GPIO_WritePin(GPIO_TypeDef *g, uint32_t pin, GPIO_PinState s);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin);
static inline void HAL_GPIO_Init(GPIO_TypeDef *g, GPIO_InitTypeDef *i) { (void)g; (void)i; }

typedef struct { uint32_t CR1, PSC, ARR, CCMR1, CCER, DIER, SR; } TIM_TypeDef;
extern TIM_TypeDef tim1, tim13;
#define TIM1 (&tim1)
#define TIM13 (&tim13)
#define TIM_SR_CC1IF 2u
#define TIM_SR_CC2IF 4u
#define TIM_DIER_CC1IE 2u
#define TIM_DIER_CC2IE 4u
#define TIM_CCMR1_CC1S_0 1u
#define TIM_CCMR1_IC1F_Pos 4
#define TIM_CCMR1_CC2S_0 0x100u
#define TIM_CCMR1_IC2F_Pos 12
#define TIM_CCER_CC1E 1u
#define TIM_CCER_CC1P 2u
#define TIM_CCER_CC2E 0x10u
#define TIM_CCER_CC2P 0x20u
#define TIM_CR1_CEN 1u

/* Le compteur de cycles avance à chaque lecture, pour que delay_us() se termine */
typedef struct { uint32_t LAR, CTRL, cyc; } DWT_TypeDef;
extern DWT_TypeDef dwt;
extern uint32_t SystemCoreClock;
#define DWT (dwt.cyc += 1000u, &dwt)
#define CYCCNT cyc
#define DWT_CTRL_CYCCNTENA_Msk 1u
typedef struct { uint32_t DEMCR; } CoreDebug_TypeDef;
extern CoreDebug_TypeDef core_debug;
#define CoreDebug (&core_debug)
#define CoreDebug_DEMCR_TRCENA_Msk 1u

typedef struct { uint32_t Request, Direction, PeriphInc, MemInc, PeriphDataAlignment, MemDataAlignment, Mode, Priority, FIFOMode; } DMA_InitTypeDef;
typedef struct { int Instance; DMA_InitTypeDef Init; } DMA_HandleTypeDef;
enum { DMA1_Stream0, DMA1_Stream1, DMA_REQUEST_SPI5_RX, DMA_REQUEST_SPI5_TX, DMA_PERIPH_TO_MEMORY, DMA_MEMORY_TO_PERIPH,
       DMA_PINC_DISABLE, DMA_MINC_ENABLE, DMA_PDATAALIGN_BYTE, DMA_MDATAALIGN_BYTE, DMA_NORMAL, DMA_PRIORITY_HIGH, DMA_FIFOMODE_DISABLE };
static inline void HAL_DMA_Init(DMA_HandleTypeDef *h) { (void)h; }
static inline void HAL_DMA_IRQHandler(DMA_HandleTypeDef *h) { (void)h; }
#define __HAL_LINKDMA(h, f, d) ((void)0)

typedef struct { uint32_t CFG1; } SPI_TypeDef;
extern SPI_TypeDef spi5;
#define SPI5 (&spi5)
#define SPI_CFG1_MBR 0xFFu
#define MODIFY_REG(r, m, v) ((r) = ((r) & ~(uint32_t)(m)) | (v))
typedef struct {
    uint32_t Mode, Direction, DataSize, CLKPolarity, CLKPhase, NSS, BaudRatePrescaler, FirstBit, TIMode, CRCCalculation,
        NSSPMode, NSSPolarity, FifoThreshold, MasterSSIdleness, MasterInterDataIdleness, MasterReceiverAutoSusp,
        MasterKeepIOState, IOSwap;
} SPI_InitTypeDef;
typedef struct { SPI_TypeDef *Instance; SPI_InitTypeDef Init; } SPI_HandleTypeDef;
enum { SPI_BAUDRATEPRESCALER_4 = 1, SPI_BAUDRATEPRESCALER_8, SPI_BAUDRATEPRESCALER_16, SPI_BAUDRATEPRESCALER_32,
       SPI_BAUDRATEPRESCALER_64, SPI_BAUDRATEPRESCALER_128, SPI_BAUDRATEPRESCALER_256, SPI_MODE_MASTER, SPI_DIRECTION_2LINES,
       SPI_DATASIZE_8BIT, SPI_POLARITY_LOW, SPI_PHASE_2EDGE, SPI_NSS_SOFT, SPI_FIRSTBIT_MSB, SPI_TIMODE_DISABLE,
       SPI_CRCCALCULATION_DISABLE, SPI_NSS_PULSE_DISABLE, SPI_NSS_POLARITY_LOW, SPI_FIFO_THRESHOLD_01DATA,
       SPI_MASTER_SS_IDLENESS_00CYCLE, SPI_MASTER_INTERDATA_IDLENESS_00CYCLE, SPI_MASTER_RX_AUTOSUSP_DISABLE,
       SPI_MASTER_KEEP_IO_STATE_ENABLE, SPI_IO_SWAP_DISABLE };
static inline void HAL_SPI_Init(SPI_HandleTypeDef *h) { (void)h; }
static inline void HAL_SPI_IRQHandler(SPI_HandleTypeDef *h) { (void)h; }
static inline void HAL_SPI_Abort(SPI_HandleTypeDef *h) { (void)h; }
HAL_StatusTypeDef HAL_SPI_TransmitReceive_DMA(SPI_HandleTypeDef *h, const uint8_t *tx, uint8_t *rx, uint16_t n);
static inline uint32_t HAL_RCC_GetPCLK2Freq(void) { return 100000000u; }

typedef enum { DMA1_Stream0_IRQn, DMA1_Stream1_IRQn, SPI5_IRQn, TIM8_UP_TIM13_IRQn, TIM1_CC_IRQn } IRQn_Type;
static inline void HAL_NVIC_SetPriority(IRQn_Type i, int p, int s) { (void)i; (void)p; (void)s; }
static inline void HAL_NVIC_EnableIRQ(IRQn_Type i) { (void)i; }
#define __HAL_RCC_GPIOF_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOJ_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOK_CLK_ENABLE() ((void)0)
#define __HAL_RCC_SPI5_CLK_ENABLE() ((void)0)
#define __HAL_RCC_DMA1_CLK_ENABLE() ((void)0)
#define __HAL_RCC_TIM13_CLK_ENABLE() ((void)0)
#define __HAL_RCC_TIM1_CLK_ENABLE() ((void)0)
