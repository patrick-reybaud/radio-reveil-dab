/* Blocs versionnés et protégés par CRC-32 au-dessus de storage_backend.h (usage interne). */
#ifndef BLOB_H
#define BLOB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "storage_backend.h"

/* Charge un bloc de taille exacte len et de version ver. false si absent ou invalide. */
bool blob_load(store_key_t key, uint16_t ver, void *data, size_t len);
/* Charge un bloc de taille variable, max au plus. Retourne sa taille, 0 si absent ou invalide. */
size_t blob_load_max(store_key_t key, uint16_t ver, void *data, size_t max);
bool blob_save(store_key_t key, uint16_t ver, const void *data, size_t len);
uint32_t blob_crc32(const void *data, size_t len);

#endif
