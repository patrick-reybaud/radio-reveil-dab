/* Ce que ethphy.c utilise de la HAL, relié au bus simulé de test_eth.c */
#pragma once
#include <stdint.h>
typedef struct { int id; } GPIO_TypeDef;
extern GPIO_TypeDef gpio_a, gpio_c;
#define GPIOA (&gpio_a)
#define GPIOC (&gpio_c)
#define GPIO_PIN_1 0x0002u
#define GPIO_PIN_2 0x0004u
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT_PP, GPIO_MODE_OUTPUT_OD, GPIO_MODE_ANALOG };
enum { GPIO_NOPULL, GPIO_PULLUP };
enum { GPIO_SPEED_FREQ_LOW };
typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin);
#define __HAL_RCC_GPIOA_CLK_ENABLE() ((void)0)
#define __HAL_RCC_GPIOC_CLK_ENABLE() ((void)0)
