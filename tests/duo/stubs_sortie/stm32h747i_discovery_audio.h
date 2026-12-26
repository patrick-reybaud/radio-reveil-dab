/* Ce que audio_out.c demande à la carte et à son pilote audio, réduit à rien */
#pragma once
#include <stdint.h>
typedef int HAL_StatusTypeDef;
typedef struct { int unused; } SAI_HandleTypeDef;
typedef struct {
    uint32_t PeriphClockSelection, Sai1ClockSelection;
    struct { uint32_t PLL2M, PLL2N, PLL2FRACN, PLL2P, PLL2Q, PLL2R, PLL2RGE, PLL2VCOSEL; } PLL2;
} RCC_PeriphCLKInitTypeDef;
enum { RCC_PERIPHCLK_SAI1, RCC_SAI1CLKSOURCE_PLL2, RCC_PLL2VCIRANGE_0, RCC_PLL2VCOMEDIUM };
static inline HAL_StatusTypeDef HAL_RCCEx_PeriphCLKConfig(RCC_PeriphCLKInitTypeDef *c) { (void)c; return 0; }
#define __HAL_RCC_PLL2FRACN_DISABLE() ((void)0)
#define __HAL_RCC_PLL2FRACN_CONFIG(v) ((void)(v))
#define __HAL_RCC_PLL2FRACN_ENABLE() ((void)0)
#define __HAL_RCC_GPIOJ_CLK_ENABLE() ((void)0)
typedef struct { uint32_t OSPEEDR; } GPIO_TypeDef;
extern GPIO_TypeDef test_gpio;
#define GPIOE (&test_gpio)
#define GPIOG (&test_gpio)
#define GPIOJ (&test_gpio)
enum { GPIO_PIN_5 = 32, GPIO_MODE_OUTPUT_PP = 1, GPIO_NOPULL = 0, GPIO_SPEED_FREQ_LOW = 0 };
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
typedef struct { uint32_t Pin, Mode, Pull, Speed; } GPIO_InitTypeDef;
static inline void HAL_GPIO_WritePin(GPIO_TypeDef *g, uint32_t pin, GPIO_PinState s) { (void)g, (void)pin, (void)s; }
static inline void HAL_GPIO_Init(GPIO_TypeDef *g, GPIO_InitTypeDef *i) { (void)g, (void)i; }
#define GPIO_OSPEEDR_OSPEED4 0u
#define GPIO_OSPEEDR_OSPEED5 0u
#define GPIO_OSPEEDR_OSPEED6 0u
#define GPIO_OSPEEDR_OSPEED7 0u
#define GPIO_OSPEEDR_OSPEED4_0 0u
#define GPIO_OSPEEDR_OSPEED5_0 0u
#define GPIO_OSPEEDR_OSPEED6_0 0u
#define GPIO_OSPEEDR_OSPEED7_0 0u
#define MODIFY_REG(reg, clear, set) ((reg) = ((reg) & ~(clear)) | (set))
typedef struct { uint32_t Device, SampleRate, BitsPerSample, ChannelsNbr, Volume; } BSP_AUDIO_Init_t;
enum { AUDIO_OUT_DEVICE_HEADPHONE = 1, AUDIO_RESOLUTION_16B = 16, BSP_ERROR_NONE = 0 };
static inline int BSP_AUDIO_OUT_Init(uint32_t i, BSP_AUDIO_Init_t *p) { (void)i, (void)p; return 0; }
static inline int BSP_AUDIO_OUT_Play(uint32_t i, uint8_t *b, uint32_t n) { (void)i, (void)b, (void)n; return 0; }
static inline int BSP_AUDIO_OUT_Stop(uint32_t i) { (void)i; return 0; }
static inline int BSP_AUDIO_OUT_DeInit(uint32_t i) { (void)i; return 0; }
static inline void BSP_AUDIO_OUT_IRQHandler(uint32_t i) { (void)i; }
