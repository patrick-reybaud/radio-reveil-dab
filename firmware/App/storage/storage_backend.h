/* Stockage brut d'un bloc par clé. Carte : flash interne (journal) ; simulateur : fichiers. */
#ifndef STORAGE_BACKEND_H
#define STORAGE_BACKEND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Clés de 1 à 8 (storage_flash.c les recopie toutes quand il change de secteur) */
typedef enum {
    STORE_SETTINGS = 1,
    STORE_STATIONS = 2,
    STORE_FAVS = 3,         /* émissions favorites du replay */
    STORE_WEBFAVS = 4,      /* radios en ligne favorites */
    STORE_WEBLAST = 5,      /* dernière radio en ligne écoutée */
    STORE_WEBPRESETS = 6,   /* radios en ligne gardées sur les touches de présélection */
    STORE_SPKPROF = 7,      /* profils des enceintes Bluetooth (spkprof.h) */
} store_key_t;

/* Lit le dernier bloc écrit pour la clé. Retourne la taille lue, 0 si absent ou invalide. */
size_t storage_read(store_key_t key, void *buf, size_t max);
bool storage_write(store_key_t key, const void *buf, size_t len);

#endif
