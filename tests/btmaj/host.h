/* Flash interne et identité du chargeur : des tableaux du programme d'essai. Inclus avant tout. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern uint8_t *host_flash, host_boot[];   /* host_flash : vue du processeur, en lecture seule */
uint32_t host_app_size(void);
#define FW_APP_PTR ((const uint8_t *)(host_flash + 0x20000))
#define FW_BOOT_PTR ((const uint8_t *)host_boot)
#define FW_APP_SIZE host_app_size()
#define BOOT_HOST_TEST
#define section(nom) unused      /* sections du STM32 : sans objet ici */
