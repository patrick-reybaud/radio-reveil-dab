/* Profils des enceintes Bluetooth : ce qui fait jouer le poste et une enceinte ensemble dépend de
 * l'enceinte (duo.h). Pour chacune, reconnue à son adresse : le retard à donner au haut-parleur du
 * poste, l'écart de volume entre les deux, et si ces valeurs viennent d'une mesure par le micro
 * d'un téléphone ou d'un réglage à la main. Huit enceintes ; la neuvième prend la place de celle qui
 * a servi il y a le plus longtemps.
 *
 * Aucun verrou ici : l'appelant (bt/duoctl.c) en tient un. Sans matériel : make -C tests/duo. */
#ifndef SPKPROF_H
#define SPKPROF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPKPROF_MAX 8
#define SPKPROF_VOL_MAX 250         /* dixièmes de dB : jusqu'à 25,0 dB entre les deux (200 avant la radio 0.18.2) */

typedef struct {
    uint8_t addr[6];
    uint8_t delay;          /* comme settings_t.spk_delay : 0 = valeur d'origine, sinon (n - 1) pas de 5 ms (duo_delay_ms) */
    uint8_t vol_local;      /* de combien le poste reste en dessous de l'enceinte, 0 à SPKPROF_VOL_MAX */
    uint8_t vol_remote;     /* ou elle en dessous de lui */
    uint8_t measured;       /* bit 0 : valeurs mesurées par le micro d'un téléphone (SPKPROF_MEASURED) ; bits 1 à 7,
                             * depuis la radio 0.19.0 : niveau du bip éclair de cette enceinte (SPKPROF_BIP), 0 tant
                             * que les micros du module ne l'ont jamais mesurée. Une radio plus ancienne n'y lit
                             * qu'un oui ou un non. */
    uint16_t stamp;         /* dernier usage : le plus petit est le plus ancien */
} spkprof_t;

#define SPKPROF_MEASURED(p) (((p)->measured & 1u) != 0)
#define SPKPROF_BIP(p) ((uint8_t)((p)->measured >> 1))
#define SPKPROF_BIP_MAX 127

/* Adresse telle que le module la donne (« F4:4E:FD:AA:BB:CC », majuscules ou minuscules) ; false si
 * ce n'en est pas une */
bool spkprof_addr(const char *text, uint8_t out[6]);

/* Charge la table gardée (ou part d'une table vide) */
void spkprof_init(void);
/* Profil de cette enceinte, ou NULL. `use` : elle sert maintenant, elle devient la plus récente. */
const spkprof_t *spkprof_find(const uint8_t addr[6], bool use);
/* Crée ou remplace le profil de cette enceinte, qui devient la plus récente. `bip` : 0 à SPKPROF_BIP_MAX. */
void spkprof_put(const uint8_t addr[6], uint8_t delay, uint8_t vol_local, uint8_t vol_remote, bool measured, uint8_t bip);
int spkprof_count(void);

/* Écriture : true si la table a changé depuis le dernier spkprof_blob(). Le bloc rendu est à donner à
 * spkprof_write(), hors de tout verrou (l'écriture en flash prend du temps). */
bool spkprof_dirty(void);
size_t spkprof_blob(void *out, size_t max);
void spkprof_write(const void *blob, size_t len);
#define SPKPROF_BLOB_MAX 128

#endif
