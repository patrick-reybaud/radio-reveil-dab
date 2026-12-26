/* FreeRTOS réduit à ce que btctl.c en demande (test_btctl.c) */
#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Compté : un bouchon qui prendrait un verrou sur la carte (stockage, liaison) vérifie qu'il vaut 0 */
__attribute__((weak)) int stub_critical;
#define taskENTER_CRITICAL() ((void)stub_critical++)
#define taskEXIT_CRITICAL() ((void)stub_critical--)
