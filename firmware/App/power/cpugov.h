/* Vitesse du processeur selon sa charge. La logique seule, sans matériel (essai sur Mac :
 * make -C tests/horloge) ; la mesure et le changement d'horloge sont dans cpuclk.c.
 *
 * Le cœur tourne à 200 MHz, la moitié de ce qu'il peut : il consomme et rayonne moins. Rien n'a
 * permis de mesurer sur la carte ce que demande le décodage HE-AAC v2 : la charge est donc mesurée
 * en marche, et le cœur reprend 400 MHz
 *   - dès qu'on touche l'écran, pour que l'interface reste aussi vive qu'avant ;
 *   - dès que la charge approche de la saturation.
 * Il y reste tant que la charge, mesurée à 400 MHz, n'est pas retombée assez bas pour que 200 MHz
 * suffisent largement, pendant une minute entière : une charge par à-coups (image du diaporama)
 * ne le fait pas osciller.
 */
#ifndef CPUGOV_H
#define CPUGOV_H

#include <stdbool.h>
#include <stdint.h>

#define CPUGOV_PERIOD_MS 250    /* durée d'une fenêtre de mesure */
#define CPUGOV_SLOW_MHZ 200
#define CPUGOV_FAST_MHZ 400
#define CPUGOV_LOAD_NOW 90      /* à 200 MHz : une fenêtre à cette charge (%) suffit pour accélérer */
#define CPUGOV_LOAD_HIGH 75     /* à 200 MHz : deux fenêtres de suite à cette charge aussi */
#define CPUGOV_LOAD_CALM 30     /* à 400 MHz : charge sous laquelle 200 MHz suffiraient largement */
#define CPUGOV_HOLD_S 60        /* à 400 MHz : calme exigé avant de ralentir */

#define CPUGOV_HOLD_QUIET_S 2   /* … et en mode CPUGOV_QUIET */

/* AUTO : selon la charge et le toucher. FAST, SLOW : vitesse imposée (SLOW : essais à la console
 * seulement, rien ne le relève si le cœur sature). QUIET : 200 MHz pour la recherche du bruit de
 * fond, où le toucher ne doit pas accélérer ; la charge, elle, le peut toujours, et le calme exigé
 * pour revenir à 200 MHz est court. */
typedef enum { CPUGOV_AUTO, CPUGOV_FAST, CPUGOV_SLOW, CPUGOV_QUIET } cpugov_mode_t;

typedef struct {
    uint16_t mhz;       /* vitesse en cours */
    uint8_t high;       /* fenêtres chargées de suite, à 200 MHz */
    uint16_t calm;      /* fenêtres calmes de suite, à 400 MHz */
    uint16_t boosts;    /* accélérations demandées par la charge, pas par le toucher */
    bool skip;          /* la fenêtre suivante chevauche un changement de vitesse : ignorée */
} cpugov_t;

void cpugov_init(cpugov_t *g);
/* Une fenêtre de CPUGOV_PERIOD_MS vient de finir à cette charge (0..100) ; `touched` : l'écran a été
 * touché pendant ce temps. Retourne la vitesse à prendre, en MHz. */
uint16_t cpugov_step(cpugov_t *g, cpugov_mode_t mode, uint8_t load, bool touched);

#endif
