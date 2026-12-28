/* Ce que les micros du module ont entendu des deux bips de synchronisation (module 0.18.0).
 *
 * Pour faire jouer le poste et une enceinte ensemble, la radio retarde son haut-parleur du temps que met
 * l'enceinte à jouer (firmware/App/audio/duo.h). Ce temps change à chaque connexion : il faut le mesurer.
 * La radio coupe le programme et joue au même échantillon un balayage de 80 ms dans chaque voie, montant
 * de 1000 à 5000 Hz dans le poste, descendant dans l'enceinte (bips.h, « bip éclair » ; 20 ms depuis la radio
 * 0.20.0, au milieu d'un silence, celui de l'enceinte à son plein niveau). Les micros de la
 * carte, enfermés dans le poste, entendent celui du poste aussitôt, celui de l'enceinte après son retard :
 * l'écart entre les deux arrivées est le retard à donner au poste, tel quel.
 *
 * L'analyse ramène la bande des balayages autour de zéro, à 4000 échantillons par seconde, y cherche chaque
 * balayage par corrélation avec son modèle, et juge la ressemblance : ce que la
 * corrélation trouve, rapporté à tout ce que le micro a reçu pendant ces 80 ms. Un balayage seul donne 1,
 * du bruit ou de la musique 0,1 environ, quelle que soit leur force : le programme encore audible au début
 * de l'écoute ne passe pas pour un bip, et un bip plus faible que le bruit de la pièce se trouve encore.
 *
 * Rien d'ici ne dépend de la carte : essayé sur Mac avec les vrais balayages de la radio
 * (make -C tests/micro).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ECOUTE_FE 16000u        /* échantillons par seconde */
#define ECOUTE_MAX_MS 1500u     /* la plus longue écoute */
#define ECOUTE_ECART_MIN_MS 100u /* l'enceinte ne peut pas jouer moins de 100 ms après le poste */
#define ECOUTE_BIP_MIN_MS 10u   /* durées de balayage admises */
#define ECOUTE_BIP_MAX_MS 80u
#define ECOUTE_BIP_AVANT_MS 80u /* celle des radios d'avant la version 0.20.0, qui ne la disent pas */

typedef enum {
    ECOUTE_OK = 0,
    ECOUTE_MUET,        /* le micro ne donne rien : pas même un souffle */
    ECOUTE_POSTE,       /* le bip du poste n'est pas dans l'écoute */
    ECOUTE_ENCEINTE,    /* celui de l'enceinte non plus, là où il était attendu */
    ECOUTE_MEMOIRE,     /* pas de mémoire pour l'analyse */
} ecoute_raison_t;

typedef struct {
    ecoute_raison_t raison;
    int32_t retard;                     /* de l'enceinte sur le poste, en dixièmes de milliseconde */
    int16_t niv_poste, niv_enceinte;    /* force de chaque bip au micro, en dixièmes de dB sous la pleine échelle */
    int16_t net_poste, net_enceinte;    /* ressemblance, en millièmes : 1000 un balayage seul, 100 du bruit */
    int16_t fond;                       /* bruit de fond entre les deux, dixièmes de dB sous la pleine échelle */
    int16_t crete;                      /* le plus fort échantillon de toute l'écoute, de même */
    uint16_t ms_poste;                  /* arrivée du bip du poste, depuis le début de l'écoute */
    uint8_t sature;                     /* bip trop fort pour le micro : 1 celui du poste, 2 celui de l'enceinte, 3 les
                                         * deux. Le retard reste bon (l'écrêtage ne déplace pas le maximum de la
                                         * corrélation) : c'est pour baisser les bips la fois suivante. */
} ecoute_t;

/* Mémoire de travail : 3 n / 4 + 1700 nombres de 4 octets au plus (80 Ko), pris d'un bloc et rendus à
 * la fin. Calcul : de l'ordre de 0,1 s par écoute sur le module. */
typedef struct {
    void *(*prendre)(size_t octets);
    void (*rendre)(void *bloc);
} ecoute_mem_t;

/* `son` : `n` échantillons à ECOUTE_FE. Le bip de l'enceinte est cherché de `min_ms` à `max_ms` après
 * celui du poste (jamais avant ECOUTE_ECART_MIN_MS) ; `bip_ms` : durée des balayages joués par la radio.
 * Le résultat est toujours rempli. */
void ecoute_analyse(const int16_t *son, size_t n, unsigned min_ms, unsigned max_ms, unsigned bip_ms, const ecoute_mem_t *mem,
                    ecoute_t *r);

/* Le mot de la raison, tel qu'il part vers la radio (« MIC ERR ENCEINTE ») */
const char *ecoute_mot(ecoute_raison_t raison);
