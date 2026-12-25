/* Flash externe de la carte (QSPI, 128 Mo), un accès à la fois.
 *
 * Trois usages : la mise à jour sans fil (bt/fwupdate.c, tâche de liaison), les sons de
 * l'utilisateur (audio/sons.c : rangés par la tâche de liaison, lus par la tâche audio quand un
 * réveil sonne) et le journal du poste (storage/journal.c : écrit par sa tâche, lu par la tâche de
 * liaison pour la page de configuration). Le pilote de ST n'accepte pas deux appels à la fois :
 * chaque fonction prend un verrou. Un effacement le garde jusqu'à une seconde.
 *
 * Carte : storage/extflash.c. Simulateur : sim/extflash_sim.c (un fichier). Plan des zones :
 * bt/fw_stage.h pour la mise à jour, audio/sons.c pour les sons, storage/journal.h pour le journal.
 */
#ifndef EXTFLASH_H
#define EXTFLASH_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    EXTFLASH_ERASE_8K,      /* un en-tête */
    EXTFLASH_ERASE_128K,    /* un bloc de données */
} extflash_erase_t;

/* Initialise la flash au premier appel. false : elle ne répond pas. */
bool extflash_open(void);
bool extflash_read(uint32_t addr, void *buf, uint32_t n);
/* Comme extflash_read, sans attendre plus de `wait_ms` qu'un autre accès se termine.
 * Retourne 1 (lu), 0 (erreur de lecture) ou -1 (flash occupée, rien n'est lu). */
int extflash_read_try(uint32_t addr, void *buf, uint32_t n, uint32_t wait_ms);
/* `n` pair : deux puces en parallèle, un octet sur deux chacune */
bool extflash_write(uint32_t addr, const void *buf, uint32_t n);
bool extflash_erase(uint32_t addr, extflash_erase_t size);
/* Identifiant des puces, pour l'essai de la console */
void extflash_read_id(uint8_t id[6]);

#endif
