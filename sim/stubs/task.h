#pragma once
/* une seule tâche : rien à attendre (audio/sons.c, partagé avec la carte) */
#define vTaskDelay(ticks) ((void)(ticks))
