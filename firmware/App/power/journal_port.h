/* Ce que le journal (storage/journal.c) demande à la carte. Rangé ici, hors de son dossier, pour que
 * le banc tests/journal lui donne sa propre version. */
#ifndef JOURNAL_PORT_H
#define JOURNAL_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "stm32h7xx_hal.h"
#include "task.h"

/* Mémoire DTCM, hors de la zone que le démarrage met à zéro (script de lien) : elle garde son
 * contenu d'un redémarrage à l'autre tant que la carte est alimentée, le chargeur n'y touche pas, et
 * elle n'est pas derrière le cache. */
#define JRN_NOINIT __attribute__((section(".journal_noinit")))

/* Interruptions masquées quelques microsecondes : vaut dans une tâche, une interruption, une faute */
static inline uint32_t jrn_lock(void)
{
    uint32_t key = __get_PRIMASK();
    __disable_irq();
    return key;
}

static inline void jrn_unlock(uint32_t key)
{
    __set_PRIMASK(key);
}

static inline bool jrn_in_task(void)
{
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && !(SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk);
}

/* Priorité la plus basse : la flash se fait attendre (un effacement dure un dixième de seconde,
 * une seconde au pire), jamais le reste du poste. 3 Ko de pile : mise en forme et pilote de la flash. */
static inline void *jrn_task_create(void (*fn)(void *))
{
    TaskHandle_t h = NULL;
    xTaskCreate(fn, "journal", 768, NULL, 1, &h);
    return h;
}

static inline void jrn_task_wait(uint32_t ms)
{
    if (ms)
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

static inline void jrn_task_wake(void *h)
{
    xTaskNotifyGive((TaskHandle_t)h);
}

static inline void jrn_sleep(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

#endif
