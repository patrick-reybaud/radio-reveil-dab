/* Poste et enceinte ensemble : qui joue quoi quand une enceinte Bluetooth est en marche.
 *
 * Tient les réglages de l'enceinte reliée (son profil, storage/spkprof.h : retard du poste, volume
 * retiré de chaque côté), les applique à la sortie audio (audio/duo.h), lance les bips de mesure
 * (audio/bips.h) et répond à la page de mesure du module, qui règle tout cela avec le micro d'un
 * téléphone.
 *
 * Messages du module (événements) :
 *   SYNC ?                                  où en est la radio
 *   SYNC BIPS <cycles>                      lance les bips, 1 à 30 cycles de 4 s ; 0 les arrête. Ils sont
 *                                           forts, où que soit le volume d'écoute (DUOCTL_BIPS_VOLUME)
 *   SYNC REGLE <retard> <poste> <enceinte> <mesuré>
 *                                           retard du poste en ms (0 à 1000), volumes en dixièmes de dB
 *                                           (0 à -200) ; gardés dans le profil de l'enceinte. Mesuré : 1 si
 *                                           ces valeurs viennent du micro, 0 si on les a réglées à la main
 *   SYNC MODE <0-3>                         duo_mode_t
 * Réponses de la radio (commandes), à chaque message et à chaque changement :
 *   SYNC ETAT <phase> <mode> <retard> <poste> <enceinte> <mesuré>
 *                                           phase 0 : pas d'enceinte en marche, 1 : prête, 2 : bips en cours
 *   SYNC ERR ENCEINTE | ARG | REVEIL | VEILLE | SON
 *                                           pas d'enceinte ; demande illisible ou hors bornes ; un réveil ou un
 *                                           minuteur sonne ; poste en veille (son ampli est coupé) ; la station écoutée n'est pas à 48 kHz (les bips n'auraient pas leur durée)
 *
 * Partagé avec le simulateur ; sans matériel : make -C tests/duo. */
#ifndef DUOCTL_H
#define DUOCTL_H

#include <stdbool.h>
#include <stdint.h>

#define DUOCTL_MODULE_MIN "0.17.0"  /* première version du module dont la page mesure au micro */
#define DUOCTL_BIPS_MAX 30
/* Volume des bips : le micro d'un téléphone, à quelques mètres, doit les entendre nettement au-dessus de la
 * pièce. Au volume d'écoute (53 au poste du 27/12/2026, soit -23 dB), la mesure n'aboutissait pas. Celui de
 * l'écoute s'il est plus haut, et jamais plus que le volume maximal réglé. */
#define DUOCTL_BIPS_VOLUME 85

typedef struct {
    bool speaker;               /* une enceinte joue le son du poste */
    bool awake;                 /* le poste est en marche : la mesure est possible */
    bool profile;               /* les réglages sont ceux d'une enceinte connue (reliée, ou gardée et absente) */
    uint8_t mode;               /* duo_mode_t (réglage général) */
    uint16_t delay_ms;          /* retard du haut-parleur du poste */
    uint8_t vol_local;          /* dixièmes de dB retirés au poste, 0 à 200 */
    uint8_t vol_remote;         /* de même pour l'enceinte */
    bool measured;              /* retard et volumes viennent d'une mesure au micro */
    uint8_t bips;               /* cycles de bips encore à jouer */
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
