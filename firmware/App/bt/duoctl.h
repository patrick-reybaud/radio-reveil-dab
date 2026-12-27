/* Poste et enceinte ensemble : qui joue quoi quand une enceinte Bluetooth est en marche.
 *
 * Tient les réglages de l'enceinte reliée (son profil, storage/spkprof.h : retard du poste, volume
 * retiré de chaque côté), les applique à la sortie audio (audio/duo.h), lance les bips de mesure
 * (audio/bips.h) et répond à la page de mesure du module, qui règle tout cela avec le micro d'un
 * téléphone.
 *
 * Messages du module (événements) :
 *   SYNC ?                                  où en est la radio
 *   SYNC BIPS <cycles> <poste> <enceinte>   lance les bips de mesure, 1 à 30 cycles de 4 s, chaque côté à son
 *                                           niveau : dixièmes de dB sous le plein niveau, 0 à -900. Où que
 *                                           soit le volume d'écoute, mais jamais plus que le volume maximal
 *                                           réglé. SYNC BIPS 0 les arrête ; sans niveaux, -125 des deux côtés
 *   SYNC ESSAI <cycles>                     bips d'essai à l'oreille, avec le retard et l'équilibre réglés
 *   SYNC REGLE <retard> <poste> <enceinte> <mesuré>
 *                                           retard du poste en ms (0 à 1000), volumes en dixièmes de dB
 *                                           (0 à -250) ; gardés dans le profil de l'enceinte. Mesuré : 1 si
 *                                           ces valeurs viennent du micro, 0 si on les a réglées à la main
 *   SYNC MODE <0-3>                         duo_mode_t
 * Réponses de la radio (commandes), à chaque message et à chaque changement :
 *   SYNC ETAT <phase> <mode> <retard> <poste> <enceinte> <mesuré> <niveau du poste> <niveau de l'enceinte>
 *                                           phase 0 : pas d'enceinte en marche, 1 : prête, 2 : bips en cours ;
 *                                           les niveaux sont ceux des bips en cours, une fois bornés (0 et 0
 *                                           sans bips), dont la page a besoin pour comparer les deux côtés
 *   SYNC ERR ENCEINTE | ARG | REVEIL | VEILLE | SON
 *                                           pas d'enceinte ; demande illisible ou hors bornes ; un réveil ou un
 *                                           minuteur sonne ; poste en veille (son ampli est coupé) ; la station écoutée n'est pas à 48 kHz (les bips n'auraient pas leur durée)
 *
 * Partagé avec le simulateur ; sans matériel : make -C tests/duo. */
#ifndef DUOCTL_H
#define DUOCTL_H

#include <stdbool.h>
#include <stdint.h>

#define DUOCTL_MODULE_MIN "0.17.2"  /* première version du module dont la page règle d'abord les volumes */
#define DUOCTL_BIPS_MAX 30
#define DUOCTL_BIPS_LEVEL (-125)    /* niveau des bips quand la page n'en dit rien (module 0.17.0 et 0.17.1) */
/* Essai à l'oreille : le plus fort des deux, en général le poste, reste à ce niveau, l'autre monte au sien */
#define DUOCTL_EAR_LEVEL (-120)
/* Équilibre d'une enceinte jamais réglée : le poste 12 dB plus bas qu'elle. Au même niveau, une petite
 * enceinte (KALLSUP, poste du 27/12/2026) ne s'entendait presque pas à côté de lui. */
#define DUOCTL_LOCAL_DEFAULT 120

typedef struct {
    bool speaker;               /* une enceinte joue le son du poste */
    bool awake;                 /* le poste est en marche : la mesure est possible */
    bool profile;               /* les réglages sont ceux d'une enceinte connue (reliée, ou gardée et absente) */
    uint8_t mode;               /* duo_mode_t (réglage général) */
    uint16_t delay_ms;          /* retard du haut-parleur du poste */
    uint8_t vol_local;          /* dixièmes de dB dont le poste reste en dessous de l'enceinte, 0 à 250 */
    uint8_t vol_remote;         /* ou elle en dessous de lui */
    bool measured;              /* retard et volumes viennent d'une mesure au micro */
    uint8_t bips;               /* cycles de bips encore à jouer */
    bool ear;                   /* ce sont des bips d'essai à l'oreille */
    uint32_t seq;               /* change à chaque changement */
} duoctl_status_t;

/* Au démarrage, après settings_init() : lit les profils gardés */
void duoctl_init(void);

void duoctl_get(duoctl_status_t *out);

/* Depuis l'interface. Retard et volumes vont au profil de l'enceinte connue, qui n'est plus « mesuré » ;
 * sans enceinte connue, le retard est celui d'origine (settings_t.spk_delay) et les volumes n'ont pas d'objet. */
void duoctl_set_mode(uint8_t mode);
void duoctl_set_delay(uint16_t ms);
void duoctl_set_volumes(uint8_t local, uint8_t remote);
/* Bips d'essai à l'oreille, deux minutes au plus : le retard et les volumes changés pendant qu'ils jouent
 * s'entendent aussitôt. false : refusés (pas d'enceinte, poste en veille, réveil qui sonne, son autre que 48 kHz) */
bool duoctl_ear(bool on);
/* et les profils modifiés sont écrits de là, à l'écart du son (deux secondes après le dernier geste) */
void duoctl_poll(void);

/* Depuis la tâche de liaison */
void duoctl_link(bool up);
bool duoctl_event(const char *msg);     /* true : c'était un message SYNC */
/* À chaque tour : `speaker_on` l'enceinte joue, `addr` son adresse telle que le module la donne (vide ou
 * NULL si aucune n'est gardée), `ringing` un réveil ou un minuteur sonne, `awake` le poste est en marche (en
 * veille son ampli est coupé : pas de mesure) */
void duoctl_tick(bool speaker_on, const char *addr, bool ringing, bool awake);

#endif
