/* Juste ce que boot.c et fwupdate.c utilisent : la flash interne est un tableau, un reset quitte le
 * programme en cours (longjmp dans test_maj.c) */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { HAL_OK, HAL_ERROR } HAL_StatusTypeDef;

typedef struct { uint32_t cyc; } DWT_TypeDef;
extern DWT_TypeDef dwt;
#define DWT (dwt.cyc += 12345u, &dwt)
#define CYCCNT cyc
static inline uint32_t HAL_GetUIDw0(void) { return 0x12345678u; }
static inline uint32_t HAL_GetUIDw1(void) { return 0x9ABCDEF0u; }
_Noreturn void NVIC_SystemReset(void);

void HAL_IncTick(void);
uint32_t HAL_GetTick(void);
void HAL_Delay(uint32_t ms);
static inline void HAL_Init(void) {}

/* flash interne. Drapeaux d'erreur : la vraie HAL refuse d'écrire ou d'effacer tant qu'il en reste */
extern uint32_t host_flash_errors;
#define FLASH_FLAG_ALL_ERRORS_BANK1 1u
#define FLASH_FLAG_ALL_ERRORS_BANK2 2u
#define __HAL_FLASH_CLEAR_FLAG_BANK1(f) (host_flash_errors &= ~(uint32_t)(f))
#define __HAL_FLASH_CLEAR_FLAG_BANK2(f) (host_flash_errors &= ~(uint32_t)(f))
enum { QUADSPI_IRQn };
static inline void HAL_NVIC_DisableIRQ(int irq) { (void)irq; }
typedef struct { uint32_t TypeErase, Banks, Sector, NbSectors, VoltageRange; } FLASH_EraseInitTypeDef;
enum { FLASH_TYPEERASE_SECTORS, FLASH_VOLTAGE_RANGE_3, FLASH_TYPEPROGRAM_FLASHWORD, FLASH_BANK_1 = 1, FLASH_BANK_2 = 2 };
static inline HAL_StatusTypeDef HAL_FLASH_Unlock(void) { return HAL_OK; }
static inline void HAL_FLASH_Lock(void) {}
HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *e, uint32_t *err);
/* La vraie fonction prend l'adresse des données sur 32 bits ; ici, un pointeur entier */
HAL_StatusTypeDef host_flash_program(uint32_t addr, const uint8_t *data);
#define HAL_FLASH_Program(type, addr, data) ((void)(type), host_flash_program(addr, word))

/* bouton B1 */
typedef struct { int id; } GPIO_TypeDef;
extern GPIO_TypeDef gpio_c;
#define GPIOC (&gpio_c)
typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
enum { GPIO_PIN_13 = 0x2000, GPIO_MODE_INPUT = 0, GPIO_NOPULL = 0 };
typedef enum { GPIO_PIN_RESET, GPIO_PIN_SET } GPIO_PinState;
static inline void HAL_GPIO_Init(GPIO_TypeDef *g, GPIO_InitTypeDef *i) { (void)g; (void)i; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *g, uint32_t pin);
#define __HAL_RCC_GPIOC_CLK_ENABLE() ((void)0)

/* chien de garde */
typedef struct { int id; } IWDG_TypeDef;
extern IWDG_TypeDef iwdg1;
#define IWDG1 (&iwdg1)
typedef struct { uint32_t Prescaler, Reload, Window; } IWDG_InitTypeDef;
typedef struct { IWDG_TypeDef *Instance; IWDG_InitTypeDef Init; } IWDG_HandleTypeDef;
enum { IWDG_PRESCALER_256 = 6, IWDG_WINDOW_DISABLE = 4095 };
HAL_StatusTypeDef HAL_IWDG_Init(IWDG_HandleTypeDef *h);
_Noreturn void test_start_app(void);
