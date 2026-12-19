/* Fiche d'une version publiée sur GitHub (maj.txt) : lecture et contrôle de la signature.
 *
 * La fiche dit quelles versions sont publiées, et l'empreinte de leurs fichiers :
 *
 *   RRMAJ1
 *   tag v0.9.0
 *   radio 0.9.0 1140248 <SHA-256 en hexadécimal>
 *   module 0.8.0 1335808 <SHA-256 en hexadécimal>
 *   note Ce qui change, en une ligne
 *   sig <signature ECDSA P-256 de tout ce qui précède, DER en hexadécimal>
 *
 * Une ligne inconnue est ignorée. « sig » est la dernière, et couvre tous les octets qui la
 * précèdent. La signature est faite sur le Mac (scripts/publier_maj.py) avec une clé qui n'est ni
 * dans le dépôt ni sur GitHub : prendre le compte GitHub ne suffit pas pour faire installer quelque
 * chose au poste. Sans ESP-IDF : essayé sur Mac par make -C tests/majauto.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "maj_version.h"

#define MAJ_FICHE_MAX 2048       /* fiche la plus longue acceptée */
#define MAJ_NOTE_MAX 121

typedef struct {
    char version[MAJ_VERSION_MAX];
    uint32_t size;
    uint8_t sha256[32];
} maj_file_t;

typedef struct {
    char tag[32];                /* étiquette de la version : les fichiers s'y prennent */
    maj_file_t radio, module;
    char note[MAJ_NOTE_MAX];
    size_t signed_len;           /* octets couverts par la signature */
    uint8_t sig[80];
    size_t sig_len;
} maj_fiche_t;

/* false si la fiche est incomplète ou mal formée. Ne dit rien de la signature. */
bool maj_fiche_read(const char *text, size_t len, maj_fiche_t *f);

/* La signature est-elle celle de la clé publique `pem` (zéro final compris dans `pem_size`) ? */
bool maj_fiche_signed(const char *text, const maj_fiche_t *f, const unsigned char *pem, size_t pem_size);
