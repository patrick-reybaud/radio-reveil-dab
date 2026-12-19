/* Bouchons pour essayer majauto.c sur le poste : une seule tâche, pas de section critique */
#pragma once
#include <stdint.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
