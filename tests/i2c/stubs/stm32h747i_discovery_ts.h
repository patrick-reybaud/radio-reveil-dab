#pragma once
#include <cstdint>
typedef struct { uint32_t TouchDetected, TouchX, TouchY; } TS_State_t;
int32_t BSP_TS_GetState(uint32_t instance, TS_State_t *st);
