/* Mise à jour de la radio : zones de la flash externe et repères de l'image.
 *
 * Commun à l'application (App/bt/fwupdate.c, qui reçoit le fichier et le range) et au chargeur de
 * démarrage (boot/boot.c, qui l'installe). Voir docs/BLUETOOTH_ESP32.md, « Mise à jour sans fil ».
 *
 * Flash interne :
 *   0x08000000  chargeur de démarrage, un secteur de 128 Kio, jamais réécrit par une mise à jour
 *   0x08020000  application (1 664 Kio)
 *   0x081C0000  réglages et stations (App/storage)
 *
 * Flash externe QSPI (128 Mo, adresses du mode double) :
 *   0x000000    en-tête fwstage_hdr_t de l'image reçue
 *   0x020000    image reçue, telle que build/radio_reveil.bin
 *   0x200000    en-tête de la sauvegarde
 *   0x220000    sauvegarde : l'application qui tournait quand la mise à jour est arrivée
 *   0x400000    journal du poste, 4 Mio (storage/journal.h) ; le chargeur n'y touche pas
 *   0x800000    essai de la flash (« update flash »)
 *
 * Vie d'une mise à jour. Boîtier fermé, plus aucun câble n'atteint la radio : une version qui ne
 * marche pas doit s'effacer d'elle-même.
 *   1. L'application en place range l'image reçue, la vérifie, se copie alors dans la sauvegarde,
 *      écrit l'en-tête (state = PENDING) et redémarre.
 *   2. Le chargeur installe l'image (state = DONE). Elle est alors à l'essai : il compte ses
 *      démarrages dans `tries` et arme le chien de garde avant de la lancer.
 *   3. Elle se confirme (confirmed = 0) une fois que l'interface tourne et que la liaison avec le
 *      modem est établie : on pourra donc la remplacer à son tour.
 *   4. Sinon le chargeur remet la sauvegarde : au 4e démarrage sans confirmation, ou tout de suite
 *      si l'application le demande (revert = REQUESTED). B1 tenu 5 s à la mise sous tension force
 *      aussi ce retour, même pour une version confirmée ; tenu 15 s, il efface en plus les réglages.
 *
 * Figé avec le chargeur, qui ne se met pas à jour sans fil : les adresses de ces zones, le format et
 * les valeurs de l'en-tête, FW_APP_BASE et FW_APP_MAX, la position et le repère de la carte
 * d'identité (FW_INFO_OFFSET, FW_INFO_MAGIC), le contrôle fw_image_plausible(), et les secteurs des
 * réglages (banque 2, secteurs 6 et 7).
 *
 * Les champs d'état partent tous de 0xFFFFFFFF, la valeur d'une flash effacée : on peut y passer des
 * bits de 1 à 0 un par un, sans effacement, donc sans risque pour le reste de l'en-tête.
 */
#ifndef FW_STAGE_H
#define FW_STAGE_H

#include <stdint.h>

#define FW_BOOT_BASE 0x08000000u
#define FW_APP_BASE 0x08020000u
#define FW_APP_MAX (1664u * 1024u)
/* Accès en lecture à la flash interne ; redéfinis par l'essai sur Mac (tests/btmaj) */
#ifndef FW_APP_PTR
#define FW_APP_PTR ((const uint8_t *)FW_APP_BASE)
#define FW_BOOT_PTR ((const uint8_t *)FW_BOOT_BASE)
#endif

#define FWSTAGE_HDR_ADDR 0x000000u
#define FWSTAGE_IMG_ADDR 0x020000u
#define FWBACKUP_HDR_ADDR 0x200000u
#define FWBACKUP_IMG_ADDR 0x220000u
#define FWSTAGE_BLOCK 0x20000u       /* bloc d'effacement de 128 Kio (2 × 64 Kio en mode double) */
#define FWSTAGE_MAGIC 0x50555252u    /* « RRUP » */

#define FWSTAGE_PENDING 0xFFFFFFFFu  /* state : image à installer */
#define FWSTAGE_DONE 0x00000000u     /* state : image installée et vérifiée, ou abandonnée */
#define FWSTAGE_TRIES 3u             /* démarrages laissés à une nouvelle version pour se confirmer */
#define FWSTAGE_CONFIRMED 0x00000000u
#define FWREVERT_NONE 0xFFFFFFFFu
#define FWREVERT_REQUESTED 0x0000FFFFu  /* remettre la sauvegarde ; repris après une coupure */
#define FWREVERT_DONE 0x00000000u       /* la sauvegarde est en place : cette version est refusée */

typedef struct {
    uint32_t magic;      /* FWSTAGE_MAGIC */
    uint32_t size;       /* taille de l'image en octets */
    uint32_t crc;        /* CRC-32 de l'image */
    uint32_t hdr_crc;    /* CRC-32 des trois champs précédents */
    /* état de l'image reçue ; inutilisé dans l'en-tête de la sauvegarde */
    uint32_t state;      /* FWSTAGE_PENDING ou FWSTAGE_DONE */
    uint32_t tries;      /* un bit de moins à chaque démarrage à l'essai */
    uint32_t confirmed;  /* FWSTAGE_CONFIRMED une fois la version adoptée */
    uint32_t revert;     /* FWREVERT_… */
} fwstage_hdr_t;

/* Démarrages à l'essai déjà comptés */
static inline unsigned fwstage_tries_used(const fwstage_hdr_t *h)
{
    unsigned n = 0;
    for (uint32_t v = ~h->tries; v; v &= v - 1)
        n++;
    return n;
}

/* Une version est-elle installée sans s'être encore confirmée ? */
static inline int fwstage_on_trial(const fwstage_hdr_t *h)
{
    return h->state == FWSTAGE_DONE && h->confirmed != FWSTAGE_CONFIRMED && h->revert == FWREVERT_NONE;
}

/* Retour à la sauvegarde demandé et pas encore fait. Une coupure pendant l'écriture peut laisser une
 * valeur intermédiaire : elle compte comme une demande. De même, seul FWSTAGE_DONE dit une image
 * installée, et seul FWSTAGE_CONFIRMED une version adoptée. */
static inline int fwstage_revert_asked(const fwstage_hdr_t *h)
{
    return h->revert != FWREVERT_NONE && h->revert != FWREVERT_DONE;
}

/* Carte d'identité de l'application, à une position fixe de l'image (section .fw_info, juste
 * après la table des vecteurs). Elle permet de refuser un fichier qui n'est pas un micrologiciel
 * de la radio, et de lire la version d'une image sans la démarrer. */
#define FW_INFO_OFFSET 0x400u
#define FW_INFO_MAGIC 0x57465252u    /* « RRFW » */

typedef struct {
    uint32_t magic;    /* FW_INFO_MAGIC */
    char version[20];
    char built[24];    /* date et heure de compilation */
} fw_info_t;

/* Carte d'identité du chargeur, à la même position dans son secteur. Absente du premier chargeur
 * (7 décembre 2026), qui installe les mises à jour mais ne sait pas revenir en arrière : seul un
 * câble peut le remplacer, l'application doit donc pouvoir le signaler. */
#define FW_BOOT_MAGIC 0x4C425252u    /* « RRBL » */
#define FW_BOOT_VERSION 2u

typedef struct {
    uint32_t magic;    /* FW_BOOT_MAGIC */
    uint32_t version;
} fw_boot_info_t;

/* Contrôle sommaire d'une image : pile initiale en RAM, point d'entrée dans la zone de
 * l'application, carte d'identité présente. `img` pointe sur au moins FW_INFO_OFFSET + 4 octets. */
static inline int fw_image_plausible(const uint8_t *img)
{
    const uint32_t *v = (const uint32_t *)img;
    const fw_info_t *info = (const fw_info_t *)(img + FW_INFO_OFFSET);
    /* Pile en RAM, où qu'elle soit (0x20000000 à 0x3FFFFFFF : DTCM, AXI, SRAM D2 et D3). Cette règle
     * est dans le chargeur, donc définitive : une future version ne doit pas pouvoir être refusée
     * pour avoir déplacé sa pile. */
    return (v[0] & 0xE0000003u) == 0x20000000u && (v[1] & 1u) && v[1] >= FW_APP_BASE &&
           v[1] < FW_APP_BASE + FW_APP_MAX && info->magic == FW_INFO_MAGIC;
}

#endif
