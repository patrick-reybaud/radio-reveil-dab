/* Ampli du haut-parleur : son 12 V est coupé par le shield (Q1, commande AMP_EN sur D8).
 *
 * La logique seule, sans matériel : la sortie audio (audio_out.c) fournit les deux actions, et le
 * poste dit à chaque tour s'il doit se faire entendre. Séquence demandée par le shield
 * (docs/cablage_shield_alimentation.html) :
 *   - allumer : son coupé, AMP_EN à 1, 0,3 s d'attente (retard, montée du 12 V, démarrage de
 *     l'ampli), puis le son revient en fondu ;
 *   - éteindre : fondu de sortie, puis AMP_EN à 0.
 * L'ampli reste allumé 3 s après le dernier besoin : un aller-retour rapide entre la veille et la
 * radio, ou une suite de touches, ne le fait pas claquer.
 *
 * Essai sur Mac : make -C tests/ampli.
 */
#ifndef AMP_H
#define AMP_H

#include <stdbool.h>
#include <stdint.h>

#define AMP_START_MS 300     /* de AMP_EN à 1 au retour du son */
#define AMP_LINGER_MS 3000   /* maintien après le dernier besoin */
#define AMP_FADE_MS 150      /* son coupé avant de couper le 12 V */

typedef enum { AMP_OFF, AMP_STARTING, AMP_ON, AMP_STOPPING } amp_state_t;

/* enable(on) : commande AMP_EN. gate(open) : laisse passer le son vers le haut-parleur, en fondu. */
void amp_init(void (*enable)(bool on), void (*gate)(bool open));
/* À appeler régulièrement (50 ms). `want` : le poste doit se faire entendre maintenant. */
void amp_poll(uint32_t now_ms, bool want);
/* Un son bref va être joué (touche) : ampli demandé pendant `ms` */
void amp_hold(uint32_t now_ms, uint32_t ms);
/* Coupure immédiate, sans fondu : avant le mode Stop, où plus rien ne tourne */
void amp_off_now(void);
amp_state_t amp_state(void);

#endif
