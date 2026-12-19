#pragma once
/* Le simulateur n'a qu'une tâche : pas de section critique (majauto.c, partagé avec la carte) */
#include <stdint.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
