#include "i2c_bus.h"

#include <stdbool.h>

#include "FreeRTOS.h"
#include "log.h"
#include "semphr.h"
#include "stm32h747i_discovery_bus.h"
#include "task.h"

static StaticSemaphore_t lock_buf;
static SemaphoreHandle_t lock;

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
}

void i2c_bus_unlock(void)
{
    if (scheduler_running() && lock)
        xSemaphoreGive(lock);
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
