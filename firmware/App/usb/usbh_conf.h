/* Configuration de la pile ST USB Host (OTG HS + PHY ULPI USB3320, dongle C100) */
#ifndef USBH_CONF_H
#define USBH_CONF_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "stm32h7xx.h"

#define USBH_MAX_NUM_ENDPOINTS        4U
#define USBH_MAX_NUM_INTERFACES       2U
#define USBH_MAX_NUM_CONFIGURATION    1U
#define USBH_MAX_NUM_SUPPORTED_CLASS  1U
#define USBH_KEEP_CFG_DESCRIPTOR      0U
#define USBH_MAX_SIZE_CONFIGURATION   0x200U
#define USBH_MAX_DATA_BUFFER          0x200U
#define USBH_DEBUG_LEVEL              1U
#define USBH_USE_OS                   0U

#define USBH_malloc  pvPortMalloc
#define USBH_free    vPortFree
#define USBH_memset  memset
#define USBH_memcpy  memcpy

#if (USBH_DEBUG_LEVEL > 0U)
#define USBH_UsrLog(...) do { printf("usb    " __VA_ARGS__); printf("\n"); } while (0)
#define USBH_ErrLog(...) do { printf("usb    ERREUR "  __VA_ARGS__); printf("\n"); } while (0)
#else
#define USBH_UsrLog(...) do { } while (0)
#define USBH_ErrLog(...) do { } while (0)
#endif
#define USBH_DbgLog(...) do { } while (0)

#endif
