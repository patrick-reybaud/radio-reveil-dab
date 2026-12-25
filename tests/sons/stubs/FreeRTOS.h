#pragma once
/* Essai sur Mac : une seule tâche, pas de section critique */
#include <stdint.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
