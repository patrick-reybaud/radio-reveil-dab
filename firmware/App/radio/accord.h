/* Accord du récepteur DAB sur un multiplex : un essai, d'une des trois façons.
 *
 * L'ordre d'accord du récepteur répond en 0,2 s quand il ne détecte rien, en une seconde environ quand
 * il détecte un signal sans le verrouiller. Jusqu'à la radio 0.16.2 il était donné dix fois de suite,
 * puis la radio attendait deux secondes sans rien demander au récepteur, et recommençait. Journaux des
 * 25 et 26/12/2026 : « rien » pendant plus d'une minute, puis verrouillé d'un coup avec une qualité de 93
 * à 96 sur 100, au même endroit ; un autre accord a vu cinq fois un signal sans le verrouiller, puis l'a
 * reçu à 96. Le signal était là : c'est l'accroche qui échouait. Chaque ordre la fait peut-être repartir de
 * zéro (c'est une supposition : ce récepteur n'est pas documenté) ; on essaie donc aussi de le laisser
 * chercher, et l'on regarde son état pendant toutes les attentes. Le journal dit laquelle des façons a
 * verrouillé, et ce que le récepteur répondait aux essais manqués.
 *
 * Code sans matériel, essayé sur Mac face à un récepteur simulé : make -C tests/accord. */
#ifndef ACCORD_H
#define ACCORD_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ACCORD_ORDERS,      /* dix ordres d'accord de suite, puis une seconde d'attente */
    ACCORD_ALONE,       /* un seul ordre, puis cinq secondes sans y toucher */
    ACCORD_LISTEN,      /* écoute lancée sans ordre d'accord, puis cinq secondes sans y toucher */
} accord_how_t;

typedef enum {
    ACCORD_LOCKED,      /* verrouillé, écoute lancée */
    ACCORD_NOTHING,     /* essai manqué */
    ACCORD_CANCELLED,   /* `idle` a demandé d'arrêter */
    ACCORD_MUTE,        /* le récepteur ne répond plus */
} accord_result_t;

typedef struct {
    accord_how_t how;
    uint32_t ms;            /* durée de l'essai */
    uint32_t orders_ms;     /* dont ordres d'accord */
    uint8_t reply[4];       /* dernière réponse à un ordre d'accord, après l'octet de commande */
    uint16_t signal;        /* dernier état lu : 0 = parfait */
    bool waited;            /* verrouillé pendant l'attente, et non par un ordre */
} accord_info_t;

/* Laisse passer `ms` en faisant vivre l'USB ; true : arrêter (une commande attend) */
typedef bool (*accord_idle_t)(uint32_t ms);

/* Façon à employer pour l'essai `n` (à partir de 1) : les ordres une fois sur deux */
accord_how_t accord_how(unsigned n);
const char *accord_name(accord_how_t how);

/* Un essai. Verrouillé : l'écoute de ce sous-canal est lancée. */
accord_result_t accord_try(uint32_t khz, uint16_t bitrate, uint8_t subch, accord_how_t how, accord_idle_t idle,
                           accord_info_t *info);

/* Attend, sans donner d'ordre, que le récepteur se cale : données qui arrivent (FIC, ou MSC si une écoute
 * est lancée). Ce qui restait d'avant dans ses tampons ne compte pas. */
accord_result_t accord_wait(uint32_t ms, uint16_t cif, accord_idle_t idle, accord_info_t *info);

#endif
