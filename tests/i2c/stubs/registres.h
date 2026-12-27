/* Le strict nécessaire du processeur et de son pilote pour i2c_bus.c et les fonctions d'I2C de ST, avec des
 * registres qui ont des effets : lire RXDR vide l'octet reçu, écrire CR2 lance un échange (banc.cpp). */
#pragma once
#include <cstdint>
#include <cstdio>

struct reg {
    int id;
    operator uint32_t() const;
    uint32_t operator=(uint32_t v);
    uint32_t operator|=(uint32_t v) { return *this = (uint32_t)*this | v; }
    uint32_t operator&=(uint32_t v) { return *this = (uint32_t)*this & v; }
};
enum { R_CR1, R_CR2, R_ISR, R_ICR, R_TXDR, R_RXDR, R_MODER, R_BSRR, R_IDR, R_ENR };
struct I2C_TypeDef { reg CR1{R_CR1}, CR2{R_CR2}, ISR{R_ISR}, ICR{R_ICR}, TXDR{R_TXDR}, RXDR{R_RXDR}; };
struct GPIO_TypeDef { reg MODER{R_MODER}, BSRR{R_BSRR}, IDR{R_IDR}; };
struct RCC_TypeDef { reg APB4ENR{R_ENR}; };
extern I2C_TypeDef i2c4_regs;
extern GPIO_TypeDef gpiod_regs;
extern RCC_TypeDef rcc_regs;
#define I2C4 (&i2c4_regs)
#define GPIOD (&gpiod_regs)
#define RCC (&rcc_regs)

typedef enum { RESET = 0, SET = !RESET } FlagStatus;
typedef enum { HAL_OK, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef enum { HAL_UNLOCKED, HAL_LOCKED } HAL_LockTypeDef;
#define HAL_MAX_DELAY 0xFFFFFFFFU
#define UNUSED(x) (void)(x)
#define assert_param(e) ((void)0)
#define IS_I2C_MEMADD_SIZE(x) 1
#define READ_REG(R) ((uint32_t)(R))
#define WRITE_REG(R, V) ((R) = (V))
#define MODIFY_REG(R, C, S) WRITE_REG((R), ((READ_REG(R) & ~(uint32_t)(C)) | (S)))
#define SET_BIT(R, B) ((R) |= (B))
#define CLEAR_BIT(R, B) ((R) &= ~(uint32_t)(B))
#define HAL_IS_BIT_SET(R, B) (((R) & (B)) == (B))
#define __HAL_LOCK(h) do { if ((h)->Lock == HAL_LOCKED) return HAL_BUSY; (h)->Lock = HAL_LOCKED; } while (0)
#define __HAL_UNLOCK(h) ((h)->Lock = HAL_UNLOCKED)
#include "bits.h"

typedef uint32_t HAL_I2C_StateTypeDef, HAL_I2C_ModeTypeDef;
#define HAL_I2C_STATE_RESET 0x00U
#define HAL_I2C_STATE_READY 0x20U
#define HAL_I2C_STATE_BUSY 0x24U
#define HAL_I2C_STATE_BUSY_TX 0x21U
#define HAL_I2C_STATE_BUSY_RX 0x22U
#define HAL_I2C_MODE_NONE 0x00U
#define HAL_I2C_MODE_MASTER 0x10U
#define HAL_I2C_MODE_SLAVE 0x20U
#define HAL_I2C_MODE_MEM 0x40U
typedef struct {
    I2C_TypeDef *Instance;
    HAL_LockTypeDef Lock;
    HAL_I2C_StateTypeDef State;
    HAL_I2C_ModeTypeDef Mode;
    uint32_t ErrorCode;
    uint8_t *pBuffPtr;
    uint16_t XferSize, XferCount;
    void *XferISR;
} I2C_HandleTypeDef;
uint32_t HAL_GetTick(void);
#define __HAL_RCC_I2C4_CLK_ENABLE() (RCC->APB4ENR |= RCC_APB4ENR_I2C4EN)
#define __HAL_RCC_RTC_CLK_ENABLE() (RCC->APB4ENR |= RCC_APB4ENR_RTCAPBEN)
