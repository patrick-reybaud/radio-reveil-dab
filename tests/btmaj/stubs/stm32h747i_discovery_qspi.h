#pragma once
#include "stm32h7xx_hal.h"
#define BSP_ERROR_NONE 0
#define BSP_ERROR_BUSY (-3)
#define BSP_ERROR_COMPONENT_FAILURE (-5)
typedef enum { BSP_QSPI_ERASE_8K = 0x2000, BSP_QSPI_ERASE_128K = 0x20000 } BSP_QSPI_Erase_t;
enum { BSP_QSPI_QPI_MODE, BSP_QSPI_STR_TRANSFER };
typedef struct { int InterfaceMode, TransferRate; } BSP_QSPI_Init_t;
int32_t BSP_QSPI_Init(uint32_t i, BSP_QSPI_Init_t *init);
static inline int32_t BSP_QSPI_DeInit(uint32_t i) { (void)i; return 0; }
int32_t BSP_QSPI_Read(uint32_t i, uint8_t *d, uint32_t addr, uint32_t n);
int32_t BSP_QSPI_Write(uint32_t i, uint8_t *d, uint32_t addr, uint32_t n);
int32_t BSP_QSPI_EraseBlock(uint32_t i, uint32_t addr, BSP_QSPI_Erase_t size);
static inline int32_t BSP_QSPI_GetStatus(uint32_t i) { (void)i; return BSP_ERROR_NONE; }
static inline int32_t BSP_QSPI_ReadID(uint32_t i, uint8_t *id) { (void)i; (void)id; return 0; }

typedef struct { uint32_t ClockPrescaler, FifoThreshold, SampleShifting, FlashSize, ChipSelectHighTime, ClockMode, FlashID, DualFlash; } QSPI_InitTypeDef;
typedef struct { int Instance; QSPI_InitTypeDef Init; } QSPI_HandleTypeDef;
typedef struct { uint32_t FlashSize, ClockPrescaler, SampleShifting, DualFlashMode; } MX_QSPI_Init_t;
enum { QUADSPI, QSPI_CS_HIGH_TIME_4_CYCLE, QSPI_CLOCK_MODE_0, QSPI_FLASH_ID_1 };
static inline HAL_StatusTypeDef HAL_QSPI_Init(QSPI_HandleTypeDef *h) { (void)h; return HAL_OK; }
