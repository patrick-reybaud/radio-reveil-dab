/* Déclarer un bug depuis l'écran du poste : un titre saisi au clavier, et le module en fait un ticket
 * sur GitHub, avec le journal du poste (esp32/main/bug.h).
 *
 * Implémenté par App/bt/bugctl.c sur la carte et par sim/bug_sim.c dans le simulateur. Les fonctions
 * de l'interface ne bloquent pas, sauf bugctl_report(), qui prend le temps de ranger le journal en
 * flash (une demi-seconde au plus) : le module le lit dans la foulée.
 *
 * Un message de la liaison porte 47 caractères et un titre jusqu'à 80 octets : il part en plusieurs
 * messages, contrôlés par sa longueur et un CRC (esp32/main/bugcat.h). Un message perdu fait
 * recommencer l'envoi. Messages du module et suite : bug.h. Essai sur Mac : make -C tests/bug.
 */
#ifndef BUGCTL_H
#define BUGCTL_H

#include <stdbool.h>
#include <stdint.h>

#define BUGCTL_TITLE_MAX 80         /* octets (BUGCAT_TITLE_MAX du module) */
#define BUGCTL_TITLE_MIN 3
#define BUGCTL_MODULE_MIN "0.15.0"  /* première version du module qui sait déclarer un bug */

typedef enum {
    BUGCTL_IDLE,
    BUGCTL_SENDING,     /* le titre part vers le module */
    BUGCTL_WORKING,     /* le module prépare et envoie le ticket */
    BUGCTL_DONE,        /* ticket créé : `number` */
    BUGCTL_FAILED,      /* voir `error` */
} bugctl_phase_t;

typedef struct {
    bugctl_phase_t phase;
    char title[BUGCTL_TITLE_MAX + 1];   /* titre du dernier bug déclaré */
    const char *step;       /* SENDING, WORKING : ce qui se fait, à afficher */
    uint8_t percent;        /* … et où on en est, à peu près */
    uint32_t number;        /* DONE : numéro du ticket */
    uint8_t parts;          /* DONE : messages du ticket (le premier, puis les commentaires) */
    char error[160];        /* FAILED : texte à afficher */
    uint32_t seq;           /* change à chaque événement */
} bugctl_status_t;

void bugctl_get(bugctl_status_t *st);
/* Déclare un bug. Sans effet si une déclaration est en cours. */
void bugctl_report(const char *title);
/* Le résultat de la dernière déclaration a été lu */
void bugctl_clear(void);

/* --- Carte seulement (App/bt) ------------------------------------------------------------ */
/* Événement texte reçu du module (tâche de liaison) ; les autres modules le reçoivent aussi */
void bugctl_event(const char *msg);
/* Liaison établie ou perdue */
void bugctl_link(bool up);
/* À appeler régulièrement par la tâche de liaison : envois, délais dépassés, nouveaux essais */
void bugctl_poll(void);
/* Une déclaration est en cours : le module doit rester allumé, la radio ne s'endort pas (power.c) */
bool bugctl_hold(void);

#endif
