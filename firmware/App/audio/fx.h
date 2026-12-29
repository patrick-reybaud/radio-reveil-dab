/* Effets sur la radio, à la manière d'un magnétophone à bande qu'on manipule à la main.
 *
 * Tout le son décodé de la radio est aussi couché sur une « bande » : les 21 dernières secondes, en
 * PCM, dans la SDRAM. Tant qu'aucun effet n'est demandé, rien d'autre ne change : le son part vers
 * la sortie comme avant. Dès qu'un effet est voulu (fenêtre « Effets » ouverte, ou réglage sorti du
 * neutre), la tâche audio passe par ce module : une tête de lecture parcourt la bande à la vitesse
 * et dans le sens demandés, et ce qu'elle lit part vers la sortie.
 *
 *   - vitesse de ×0,5 à ×2 : la hauteur du son suit, comme sur une bande ;
 *   - lecture à l'envers ;
 *   - boucle : les dernières secondes entendues tournent sans fin ;
 *   - scratch : la tête suit le doigt posé sur le disque de la fenêtre ;
 *   - Ambient : des grains pris dans les dernières secondes, transposés, parfois retournés, noyés
 *     dans une longue réverbération. Avec une boucle, le paysage sonore se fige sur elle.
 *
 * Ralentir, reculer ou boucler fait prendre du retard sur le direct : la file différée (timeshift.h)
 * le garde, comme pour une pause. On ne dépasse pas le direct : près de lui, la vitesse est ramenée
 * à ×1.
 *
 * Portable, sans système : la tâche audio (ou le simulateur) appelle fx_tape_write et fx_render ;
 * l'interface règle les effets par les fonctions fx_set_*, d'une autre tâche, sans verrou (chaque
 * réglage tient dans un mot).
 */
#ifndef FX_H
#define FX_H

#include <stdbool.h>
#include <stdint.h>

#define FX_TAPE_FRAMES (1u << 20)   /* 21,8 s à 48 kHz, 32,8 s à 32 kHz : 4 Mio, ce qui reste en SDRAM */
#define FX_SPEED_MIN 500            /* millièmes : ×0,5 */
#define FX_SPEED_MAX 2000           /* ×2 */
#define FX_LOOP_MIN_MS 60
#define FX_LOOP_MAX_MS 8000
#define FX_TURN_UNITS 4096          /* un tour du disque */
#define FX_TURN_MS 1800             /* durée d'un tour à vitesse normale : 33 tours 1/3 */
#define FX_LIVE_MS 600              /* avance gardée sur le direct : la même que hors effets */

/* --- Réglages (interface) ------------------------------------------------------------------ */

/* Fenêtre des effets ouverte : le moteur prend la main même au neutre, pour que le scratch réponde
 * aussitôt (le tampon de sortie passe de 300 à 50 ms). */
void fx_open(bool open);
void fx_set_speed(uint16_t permille);       /* FX_SPEED_MIN..FX_SPEED_MAX, 1000 = normale */
void fx_set_reverse(bool on);
void fx_set_loop(uint16_t ms);              /* 0 = pas de boucle ; sinon les `ms` dernières entendues */
void fx_set_ambient(bool on);
void fx_set_depth(uint8_t percent);         /* Ambient : 0 = un halo autour de la radio, 100 = nappe seule */
/* Scratch : `on` tant que le doigt est sur le disque ; `delta` = rotation depuis l'appel précédent,
 * en FX_TURN_UNITS par tour (positif = sens de la lecture) ; `dt_ms` = temps écoulé depuis cet appel. */
void fx_scratch(bool on, int32_t delta, uint32_t dt_ms);
/* Tout au neutre : vitesse normale, à l'endroit, sans boucle, sans Ambient. Appelée aussi quand la
 * radio s'éteint et quand un réveil sonne : un effet ne survit pas à l'extinction. */
void fx_reset(void);

typedef struct {
    bool engaged;           /* le moteur est en service */
    uint16_t speed;         /* réglée, en millièmes */
    uint16_t speed_now;     /* vitesse réelle de la tête, en millièmes, sans signe */
    bool reverse, ambient, scratching;
    uint16_t loop_set;      /* boucle demandée (0 = aucune) */
    uint16_t loop_ms;       /* sa longueur réelle : plus courte si la bande n'en contient pas autant */
    uint8_t depth;
    uint16_t angle;         /* position du disque, 0..FX_TURN_UNITS-1 */
    uint32_t behind_ms;     /* bande disponible derrière la tête */
    bool at_live;           /* accélération retenue : la tête est au direct */
    uint32_t ends;          /* nombre de fois où la lecture à l'envers a buté sur le début de la bande */
} fx_status_t;
void fx_get(fx_status_t *st);
/* Aucun effet réglé (la fenêtre peut être ouverte) */
bool fx_neutral(void);
/* Un effet réglé déplace la tête par rapport au direct : vitesse, envers, boucle, scratch. Pas le mode Ambient,
 * ni la fenêtre seulement ouverte : le retard pris pendant ce temps n'a pas été demandé (radio.c, late_wanted). */
bool fx_shifts(void);

/* --- Moteur (tâche audio) ------------------------------------------------------------------ */

void fx_init(void);
/* Le moteur doit-il produire le son ? Vrai fenêtre ouverte, effet réglé, ou tête pas encore revenue
 * à la vitesse normale. */
bool fx_wanted(void);
/* Bande vidée (changement de station ou de fréquence d'échantillonnage) : boucle et envers tombent */
void fx_tape_reset(uint32_t rate);
uint32_t fx_rate(void);
/* Couche des trames stéréo sur la bande */
void fx_tape_write(const int16_t *frames, uint32_t n);
/* Retire de la bande ses `n` dernières trames : elles n'ont pas été entendues et seront décodées de
 * nouveau (pause) ou jamais (saut) */
void fx_tape_rewind(uint32_t n);
/* Mise en service : la tête se place `behind` trames avant le bout de la bande (ce qui attendait
 * dans le tampon de sortie et vient d'en être retiré). */
void fx_engage(uint32_t behind);
void fx_disengage(void);
/* Pause : la tête s'arrête comme une bande qu'on freine, et repart de même */
void fx_set_hold(bool hold);
/* Trames encore à décoder dans la file différée : avec fx_ahead, l'avance sur le direct */
void fx_set_reserve(uint32_t frames);
/* Trames de bande devant la tête, déjà décodées */
uint32_t fx_ahead(void);
/* Produit `n` trames stéréo (n ≤ 1024) */
void fx_render(int16_t *out, uint32_t n);
/* Sortie du moteur : recopie telles quelles jusqu'à `n` trames de bande devant la tête, qui avance ;
 * retourne le nombre de trames copiées. */
uint32_t fx_drain(int16_t *out, uint32_t n);
/* Déplace la tête de `frames` trames (saut de ±10 s) dans ce que la bande contient ; retourne ce
 * qui n'a pas pu être fait (même signe) : à l'appelant de déplacer la file différée d'autant, puis
 * de couper la bande. Une boucle en cours est abandonnée. */
int32_t fx_jump(int32_t frames);
/* Coupe : ce qui sera couché ensuite ne fait pas suite à ce que la bande contient (retour au direct,
 * saut dans la file différée). La tête va au bout de la bande, et ce qui précède n'est plus
 * accessible : ni saut, ni lecture à l'envers, ni scratch n'y retournent. Boucle et envers tombent. */
void fx_tape_cut(void);
/* Tête à vitesse normale, à l'endroit, sans boucle ni geste : la dérive d'horloge peut être réglée */
bool fx_steady(void);

#endif
