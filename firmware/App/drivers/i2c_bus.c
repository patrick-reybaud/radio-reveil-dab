#include "i2c_bus.h"

#include <stdbool.h>

#include "FreeRTOS.h"
#include "log.h"
#include "semphr.h"
#include "stm32h747i_discovery_bus.h"
#include "task.h"

static StaticSemaphore_t lock_buf;
static SemaphoreHandle_t lock;
static uint32_t n_freed;        /* remises en marche depuis le démarrage */

/* Avant le démarrage de l'ordonnanceur (initialisation), il n'y a qu'un seul fil d'exécution */
static bool scheduler_running(void)
{
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}

void i2c_bus_lock(void)
{
    if (!scheduler_running())
        return;
    taskENTER_CRITICAL();
    if (!lock)
        lock = xSemaphoreCreateMutexStatic(&lock_buf);
    taskEXIT_CRITICAL();
    xSemaphoreTake(lock, portMAX_DELAY);
    i2c_bus_repair();       /* personne d'autre ne s'en sert plus : il doit être libre, et rien n'y traîner */
}

void i2c_bus_unlock(void)
{
    if (scheduler_running() && lock)
        xSemaphoreGive(lock);
}

/* Cinq microsecondes au moins (demi-période d'une horloge à 100 kHz), aux deux vitesses du cœur : chaque
 * lecture d'un registre de l'I2C4 passe par le bus APB4 et prend plus de 50 ns */
static void half_bit(void)
{
    for (int i = 0; i < 100; i++) {
        uint32_t isr = I2C4->ISR;       /* (dans une variable : l'essai sur Mac, en C++, ne lirait rien sinon) */
        (void)isr;
    }
}

/* SCL et SDA (PD12, PD13) : sorties à drain ouvert commandées à la main, ou de nouveau au périphérique */
static void pins_manual(bool manual)
{
    BUS_I2C4_SCL_GPIO_PORT->BSRR = BUS_I2C4_SCL_PIN | BUS_I2C4_SDA_PIN;     /* lignes relâchées */
    const uint32_t both = GPIO_MODER_MODE12 | GPIO_MODER_MODE13;
    taskENTER_CRITICAL();       /* d'autres broches de ce port ont leurs bits dans le même registre */
    MODIFY_REG(BUS_I2C4_SCL_GPIO_PORT->MODER, both,
               manual ? GPIO_MODER_MODE12_0 | GPIO_MODER_MODE13_0 : GPIO_MODER_MODE12_1 | GPIO_MODER_MODE13_1);
    taskEXIT_CRITICAL();
}

static void pin(uint32_t mask, bool high)
{
    BUS_I2C4_SCL_GPIO_PORT->BSRR = high ? mask : mask << 16;
    half_bit();
}

/* Ce qui ne doit plus être là une fois un échange fini : le bus occupé, un octet reçu que personne n'a lu,
 * la fin ou le refus d'un échange que personne n'a vus */
#define LEFT_OVER (I2C_ISR_BUSY | I2C_ISR_RXNE | I2C_ISR_STOPF | I2C_ISR_NACKF)

/* Échange fini pour le pilote : il a vu la fin sur les fils, « occupé » peut mettre un instant de plus à
 * retomber. Cinquante microsecondes au plus lui sont laissées ; il n'y a rien à attendre d'ordinaire. */
static bool in_order(void)
{
    if (hbus_i2c4.State != HAL_I2C_STATE_READY)
        return false;
    for (int i = 0; i < 10 && (I2C4->ISR & LEFT_OVER) == I2C_ISR_BUSY; i++)
        half_bit();
    return !(I2C4->ISR & LEFT_OVER);
}

bool i2c_bus_repair(void)
{
    i2c_bus_check();
    if (hbus_i2c4.State == HAL_I2C_STATE_RESET || in_order())
        return false;       /* pas encore initialisé, ou en ordre : un composant qui ne répond pas, c'est autre chose */
    /* Le pilote d'I2C de ST, quand son délai expire, rend la main sans finir l'échange. Selon l'instant, le
     * périphérique garde SCL à zéro et « occupé », et tous les échanges suivants échouent ; ou il finit
     * l'échange tout seul, et l'octet que personne n'a lu décale d'un rang toutes les lectures suivantes, qui
     * ont l'air bonnes. Le couper lui fait tout oublier (RM0399 : PE à zéro pendant trois périodes au moins),
     * réglages gardés. */
    uint32_t isr = I2C4->ISR;
    I2C4->CR1 &= ~I2C_CR1_PE;
    I2C4->CR2 = 0;
    half_bit();
    /* L'esclave, lui, peut attendre la suite, SDA à zéro s'il en était à un bit nul : neuf coups d'horloge au
     * plus lui font finir son octet, puis une fin d'échange (SDA remonte pendant que SCL est haut). */
    int clocks = 0;
    pins_manual(true);
    half_bit();
    while (clocks < 9 && !(BUS_I2C4_SDA_GPIO_PORT->IDR & BUS_I2C4_SDA_PIN)) {
        pin(BUS_I2C4_SCL_PIN, false);
        pin(BUS_I2C4_SCL_PIN, true);
        clocks++;
    }
    pin(BUS_I2C4_SCL_PIN, false);
    pin(BUS_I2C4_SDA_PIN, false);
    pin(BUS_I2C4_SCL_PIN, true);
    pin(BUS_I2C4_SDA_PIN, true);
    pins_manual(false);
    I2C4->CR1 |= I2C_CR1_PE;
    hbus_i2c4.State = HAL_I2C_STATE_READY;
    hbus_i2c4.Mode = HAL_I2C_MODE_NONE;
    hbus_i2c4.ErrorCode = HAL_I2C_ERROR_NONE;
    hbus_i2c4.Lock = HAL_UNLOCKED;
    /* Au journal de plus en plus rarement (1, 2, 4, 8…) : un composant en panne le remplirait */
    n_freed++;
    if (!(n_freed & (n_freed - 1u)))
        LOGW("i2c", "bus du tactile et du codec resté au milieu d'un échange (état %08lx) : remis en marche, %d coup(s) d'horloge, %lu fois",
            (unsigned long)isr, clocks, (unsigned long)n_freed);
    return true;
}

void i2c_bus_check(void)
{
    const uint32_t need = RCC_APB4ENR_I2C4EN | RCC_APB4ENR_RTCAPBEN;
    uint32_t enr = RCC->APB4ENR;
    if ((enr & need) == need)
        return;
    __HAL_RCC_I2C4_CLK_ENABLE();
    __HAL_RCC_RTC_CLK_ENABLE();
    LOG("i2c", "horloges APB4 coupées (APB4ENR=%08lx) : relancées", (unsigned long)enr);
}
