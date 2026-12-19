/* Mise à jour par GitHub : la radio cherche une fois par jour s'il y a une nouvelle version, le dit,
 * et l'installe sur demande, ou toute seule si le réglage le permet.
 *
 * Le module va chercher (esp32/main/majnet.c) ; c'est ici qu'on décide. Une recherche laisse tout en
 * place. Une installation lance le mode mise à jour (fwupdate.h), comme le fait la page web, puis
 * enchaîne : le module d'abord, qui redémarre et fait ses preuves, la radio ensuite. Chacun garde son
 * propre retour en arrière.
 *
 * Seule, la radio n'agit que si elle ne sert à rien d'autre : en veille, sans son, sans minuteur ni
 * réveil proche, et le jour. La recherche rallume le module un instant, écran comme il est.
 *
 * Les événements du module arrivent de la tâche de liaison et sont seulement notés ; tout se décide
 * dans majauto_tick(), appelée par la boucle principale. Essai sur Mac : make -C tests/majauto.
 */
#ifndef MAJAUTO_H
#define MAJAUTO_H

#include <stdbool.h>
#include <stdint.h>

#include "maj_version.h"

#define MAJAUTO_MODULE_MIN "0.8.0"   /* première version du module qui sait aller sur GitHub */

typedef enum {
    MAJAUTO_IDLE,
    MAJAUTO_CHECKING,
    MAJAUTO_INSTALLING,
} majauto_phase_t;

typedef struct {
    majauto_phase_t phase;
    bool modem;                      /* module relié */
    bool old_modem;                  /* il ne sait pas aller sur GitHub : passer par la page web */
    char modem_version[MAJ_VERSION_MAX];     /* vide si inconnue */
    int64_t checked_utc;             /* dernière recherche aboutie, 0 si aucune depuis le démarrage */
    bool radio_new, module_new;      /* versions publiées plus récentes que celles en place */
    char radio_version[MAJ_VERSION_MAX], module_version[MAJ_VERSION_MAX];   /* versions publiées */
    char note[121];                  /* ce qu'elles changent, en une ligne */
    const char *step;                /* installation : étape en cours, à afficher */
    int8_t percent;                  /* son avancement, -1 s'il n'est pas connu */
    bool can_cancel;
    char error[96];                  /* dernier échec, vide si aucun */
} majauto_info_t;

void majauto_get(majauto_info_t *info);
/* Cherche maintenant. Sans effet si une recherche ou une installation est en cours. */
void majauto_check(void);
/* Installe les versions trouvées, module puis radio. La radio redémarre à la fin. */
void majauto_install(void);
/* Abandonne la recherche ou l'installation en cours, si c'est encore possible (can_cancel) */
void majauto_cancel(void);

/* --- Carte seulement ---------------------------------------------------------------------- */
/* À chaque passage de la boucle principale */
void majauto_tick(void);
/* Une recherche ou une installation est en cours : le module doit rester allumé, la radio ne s'endort
 * pas (power.c) */
bool majauto_hold(void);
/* Tâche de liaison : message du module, liaison établie ou perdue */
void majauto_event(const char *msg);
void majauto_link(bool up);

#endif
