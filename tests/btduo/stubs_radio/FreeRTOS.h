/* FreeRTOS réduit à ce que btctl.c en demande (test_btctl.c) */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
