/* Accord du récepteur DAB sur un multiplex : un essai, d'une des trois façons.
 *
 * La réponse à l'ordre d'accord ne dit pas toute la vérité. Journal du 26/12/2026 (radio 0.17.0) : le poste
 * joue France Inter sans une erreur ; pour passer à France Culture, dans le même multiplex, 21 ordres de
 * suite répondent « non verrouillé » pendant 32 s, alors que le tuner lit 60 à 100 (0 = parfait) ; l'écoute
 * lancée ensuite SANS ordre donne du son en 1,9 s, puis 8136 trames sans une fausse. Même chose à la mise en
 * marche, une minute plus tôt. Après un ordre « manqué », le récepteur est donc souvent calé, mais il ne
 * livre rien tant qu'une écoute n'est pas lancée : jusqu'à la 0.17.0 la radio attendait alors des données
 * que personne n'avait demandées.
 *
 * Chaque essai finit donc par une écoute, quoi qu'ait répondu l'ordre, et ce sont les données reçues qui
 * disent si le récepteur est calé. Quand il est déjà sur la bonne fréquence, le premier essai se passe
 * d'ordre. Le journal dit laquelle des façons a pris.
 *
 * Code sans matériel, essayé sur Mac face à un récepteur simulé : make -C tests/accord. */
#ifndef ACCORD_H
#define ACCORD_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ACCORD_LISTEN,      /* écoute lancée sans ordre d'accord */
    ACCORD_ORDER,       /* un ordre, puis écoute */
    ACCORD_ORDERS,      /* dix ordres au plus, trois si le tuner lit un signal, puis écoute */
} accord_how_t;

typedef enum {
    ACCORD_LOCKED,      /* calé : les données arrivent */
    ACCORD_NOTHING,     /* essai manqué */
    ACCORD_CANCELLED,   /* `idle` a demandé d'arrêter */
    ACCORD_MUTE,        /* le récepteur ne répond plus */
} accord_result_t;

typedef struct {
    accord_how_t how;
    uint32_t ms;            /* durée de l'essai */
    uint32_t orders_ms;     /* dont ordres d'accord */
    unsigned orders;        /* ordres donnés */
    uint8_t reply[4];       /* dernière réponse à un ordre d'accord, après l'octet de commande */
    uint16_t signal;        /* dernier état lu : 0 = parfait, 8000 = rien */
    bool detected;          /* un ordre a duré, ou le tuner lit un signal : il y a quelque chose ici */
    bool waited;            /* calé sans qu'un ordre ait répondu « verrouillé » */
} accord_info_t;

/* Laisse passer `ms` en faisant vivre l'USB ; true : arrêter (une commande attend) */
typedef bool (*accord_idle_t)(uint32_t ms);

/* Façon à employer pour l'essai `n` (à partir de 1). `tuned` : le récepteur est déjà sur cette fréquence. */
accord_how_t accord_how(unsigned n, bool tuned);
const char *accord_name(accord_how_t how);

/* Un essai. ACCORD_LOCKED : le son de ce sous-canal arrive. */
accord_result_t accord_try(uint32_t khz, uint16_t bitrate, uint8_t subch, accord_how_t how, accord_idle_t idle,
                           accord_info_t *info);

/* Pour lire seulement le FIC (recherche des stations, heure) : `orders` ordres au plus ; si aucun n'est
 * verrouillé, et s'il y a quelque chose ici (ou si `known` : on y a déjà capté), une écoute de ce sous-canal
 * est lancée et l'on attend le FIC. */
accord_result_t accord_fic(uint32_t khz, uint16_t bitrate, uint8_t subch, unsigned orders, bool known,
                           accord_idle_t idle, accord_info_t *info);

#endif
