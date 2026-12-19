/* Stockage brut d'un bloc par clé. Carte : flash interne (journal) ; simulateur : fichiers. */
#ifndef STORAGE_BACKEND_H
#define STORAGE_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { STORE_SETTINGS = 1, STORE_STATIONS = 2, STORE_FAVS = 3 } store_key_t;

/* Lit le dernier bloc écrit pour la clé. Retourne la taille lue, 0 si absent ou invalide. */
size_t storage_read(store_key_t key, void *buf, size_t max);
bool storage_write(store_key_t key, const void *buf, size_t len);

#endif
