#include "extflash.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "stm32h747i_discovery_qspi.h"
#include "stm32h7xx_hal.h"
#include "task.h"

static bool opened;
static SemaphoreHandle_t flash_lock;

/* Horloge de la flash externe. Le pilote de la carte la met à HCLK / 2, soit 100 MHz ici. Par
 * prudence, cette fonction remplace la sienne et divise par 5 : 40 MHz, bien assez pour ranger
 * 1 Mo. (Le nombre de cycles d'attente de lecture, lui, est dans CM7/Core/Inc/mt25tl01g_conf.h :
 * 10, et non les 8 du modèle de ST, avec lesquels la relecture arrivait décalée de 2 octets.) */
HAL_StatusTypeDef MX_QSPI_Init(QSPI_HandleTypeDef *hQspi, MX_QSPI_Init_t *Config)
{
    hQspi->Instance = QUADSPI;
    hQspi->Init.ClockPrescaler = 4;
    hQspi->Init.FifoThreshold = 1;
    hQspi->Init.SampleShifting = Config->SampleShifting;
    hQspi->Init.FlashSize = Config->FlashSize;
    hQspi->Init.ChipSelectHighTime = QSPI_CS_HIGH_TIME_4_CYCLE;
    hQspi->Init.ClockMode = QSPI_CLOCK_MODE_0;
    hQspi->Init.FlashID = QSPI_FLASH_ID_1;
    hQspi->Init.DualFlash = Config->DualFlashMode;
    return HAL_QSPI_Init(hQspi);
}

/* Le verrou naît au premier accès. Les deux premiers appelants possibles (fwupdate_init et
 * sons_init) sont dans la tâche principale, avant que la tâche de liaison existe : pas de course. */
static bool take(uint32_t wait_ms)
{
    if (!flash_lock)
        flash_lock = xSemaphoreCreateMutex();
    if (!flash_lock || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
        return true;
    return xSemaphoreTake(flash_lock, wait_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}

static void give(void)
{
    if (flash_lock && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
        xSemaphoreGive(flash_lock);
}

static bool open_locked(void)
{
    if (opened)
        return true;
    BSP_QSPI_Init_t init = {
        .InterfaceMode = BSP_QSPI_QPI_MODE,
        .TransferRate = BSP_QSPI_STR_TRANSFER,   /* le pilote impose le mode double (deux puces) */
    };
    opened = BSP_QSPI_Init(0, &init) == BSP_ERROR_NONE;
    if (!opened)
        BSP_QSPI_DeInit(0);    /* sinon le pilote se croit initialisé et l'essai suivant ne refait rien */
    return opened;
}

bool extflash_open(void)
{
    take(UINT32_MAX);
    bool ok = open_locked();
    give();
    return ok;
}

bool extflash_read(uint32_t addr, void *buf, uint32_t n)
{
    take(UINT32_MAX);
    bool ok = open_locked() && BSP_QSPI_Read(0, buf, addr, n) == BSP_ERROR_NONE;
    give();
    return ok;
}

int extflash_read_try(uint32_t addr, void *buf, uint32_t n, uint32_t wait_ms)
{
    if (!take(wait_ms))
        return -1;
    bool ok = open_locked() && BSP_QSPI_Read(0, buf, addr, n) == BSP_ERROR_NONE;
    give();
    return ok ? 1 : 0;
}

bool extflash_write(uint32_t addr, const void *buf, uint32_t n)
{
    take(UINT32_MAX);
    bool ok = open_locked() && BSP_QSPI_Write(0, (uint8_t *)(uintptr_t)buf, addr, n) == BSP_ERROR_NONE;
    give();
    return ok;
}

/* Le pilote attend lui-même la fin de l'effacement, sans rendre la main (jusqu'à 1 s par bloc au
 * pire). BSP_QSPI_GetStatus() n'est pas utilisé : en mode double puce il lit deux octets dans un
 * tampon d'un seul. */
bool extflash_erase(uint32_t addr, extflash_erase_t size)
{
    take(UINT32_MAX);
    bool ok = open_locked() &&
              BSP_QSPI_EraseBlock(0, addr, size == EXTFLASH_ERASE_8K ? BSP_QSPI_ERASE_8K : BSP_QSPI_ERASE_128K) ==
                  BSP_ERROR_NONE;
    give();
    return ok;
}

void extflash_read_id(uint8_t id[6])
{
    take(UINT32_MAX);
    if (open_locked())
        BSP_QSPI_ReadID(0, id);
    give();
}
