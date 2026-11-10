/* Décodage du FIC : ensemble, services audio, sous-canaux, labels, PTy, heure
 * (ETSI EN 300 401 §5.2 et §8). Port de dab_test/fic.py. */
#ifndef DAB_FIC_H
#define DAB_FIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DAB_FIC_LEN 384             /* 12 FIB par trame de 24 ms (mode I) */
#define DAB_FIB_LEN 32
#ifndef DAB_FIC_MAX_SERVICES
#define DAB_FIC_MAX_SERVICES 48
#endif
#define DAB_LABEL_MAX 49            /* 16 caractères, jusqu'à 3 octets UTF-8 chacun, + 0 */
#define DAB_SHORT_LABEL_MAX 25      /* 8 caractères */

#define DAB_ASCTY_MP2 0
#define DAB_ASCTY_AAC 63            /* DAB+ */

typedef struct {
    uint16_t sid;
    int8_t subch;                   /* sous-canal du composant primaire, -1 si inconnu */
    int8_t ascty;                   /* type audio (FIG 0/2), -1 si inconnu */
    uint8_t pty;                    /* genre (FIG 0/17, code international), 0 = aucun */
    char label[DAB_LABEL_MAX];      /* UTF-8, vide si pas encore reçu */
    char short_label[DAB_SHORT_LABEL_MAX];
} dab_service_t;

typedef struct {
    bool has_eid;
    uint16_t eid;
    char label[DAB_LABEL_MAX];
    char short_label[DAB_SHORT_LABEL_MAX];

    dab_service_t services[DAB_FIC_MAX_SERVICES];
    int n_services;                 /* services connus (y compris non audio, labels seuls) */
    uint16_t bitrate[64];           /* kbit/s par SubChId, 0 = inconnu */

    /* FIG 0/10 : date et heure UTC */
    bool has_time;
    int64_t utc;                    /* secondes depuis 1970 */
    uint16_t utc_ms;                /* millisecondes (forme longue), 0 sinon */
    bool utc_long;                  /* forme longue : secondes et millisecondes présentes */
    uint32_t time_seq;              /* incrémenté à chaque FIG 0/10 valide reçue */

    /* FIG 0/9 : décalage local de l'ensemble */
    bool has_lto;
    int16_t lto_min;

    uint32_t fib_ok, fib_bad;
    bool changed;                   /* usage interne */
} dab_ensemble_t;

void dab_fic_init(dab_ensemble_t *ens);

/* Analyse un ou plusieurs FIB (len multiple de 32, typiquement 384).
 * Retourne true si une information nouvelle est apparue (EId, labels, nombre de
 * sous-canaux, services ou leur sous-canal), comme Ensemble.feed() en Python. */
bool dab_fic_feed(dab_ensemble_t *ens, const uint8_t *fic, size_t len);

/* Label d'ensemble et au moins un service audio, tous avec label et débit connus. */
bool dab_fic_complete(const dab_ensemble_t *ens);

/* Services audio (sous-canal connu) triés par label sans tenir compte de la casse.
 * Retourne le nombre écrit dans out. */
int dab_fic_audio_services(const dab_ensemble_t *ens, const dab_service_t **out, int max);

const dab_service_t *dab_fic_find(const dab_ensemble_t *ens, uint16_t sid);

#endif
