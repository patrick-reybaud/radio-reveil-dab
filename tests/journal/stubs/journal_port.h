/* Banc sur Mac : une seule tâche, pas d'interruptions ; la tâche du journal est jouée par le banc,
 * qui appelle journal_step() lui-même. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define JRN_NOINIT
static inline uint32_t jrn_lock(void) { return 0; }
static inline void jrn_unlock(uint32_t key) { (void)key; }
static inline bool jrn_in_task(void) { return false; }
static inline void *jrn_task_create(void (*fn)(void *)) { (void)fn; return NULL; }
static inline void jrn_task_wait(uint32_t ms) { (void)ms; }
static inline void jrn_task_wake(void *h) { (void)h; }
static inline void jrn_sleep(uint32_t ms) { (void)ms; }
