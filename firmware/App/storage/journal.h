/* Journal du poste : les traces de la radio et celles du module, gardées dans la flash externe.
 *
 * Boîtier fermé, plus personne ne lit les ports série : ce journal est ce qui reste d'un défaut. Il
 * se lit par la page de configuration du module (bt/jrnlink.c le lui passe par la liaison).
 *
 * Chemin d'une ligne. journal_put() la dépose dans un tampon en mémoire vive, de n'importe où (tâche,
 * interruption, faute) et sans jamais attendre. Une tâche de fond la date, la met en forme et l'ajoute
 * à la flash. Le tampon est dans une mémoire que ni le démarrage ni le chargeur n'effacent : après un
 * arrêt sur erreur ou un chien de garde, les lignes qui n'avaient pas eu le temps d'aller en flash
 * (celles qui disent pourquoi) sont retrouvées au démarrage suivant.
 *
 * En flash : un anneau de JRN_BLOCKS blocs de 128 Kio, numérotés sans fin (`seq`). Le texte s'y suit
 * d'un bloc à l'autre, sans rien entre : une ligne peut être à cheval sur deux blocs. Quand l'anneau
 * est plein, le bloc le plus ancien est effacé pour recevoir la suite : 4 Mio de texte, soit des
 * semaines d'usage courant. Une ligne :
 *
 *   2026-12-25 14:03:22.123 R I bt: liaison établie
 *
 * date et heure locales (« ---------- +0000123.456 » tant que l'horloge n'est pas réglée : secondes
 * depuis le démarrage), source (R radio, M module), niveau (E erreur, W avertissement, I information),
 * module logiciel, texte. Chaque ligne a un nombre pair d'octets, complétée d'une espace au besoin :
 * la flash (deux puces en parallèle) ne s'écrit que par paires.
 */
#ifndef JOURNAL_H
#define JOURNAL_H

#include <stdbool.h>
#include <stdint.h>

enum { JRN_ERR = 0, JRN_WARN = 1, JRN_INFO = 2 };
enum { JRN_RADIO = 0, JRN_MODULE = 1 };

#define JRN_TEXT_MAX 200            /* octets de texte par ligne, module logiciel compris */

/* Plan de la flash externe (les autres zones : bt/fw_stage.h et audio/sons.c) */
#define JRN_BASE 0x00400000u
#define JRN_BLOCK 0x20000u
#define JRN_BLOCKS 32u
#define JRN_HDR 16u
#define JRN_CAP (JRN_BLOCK - JRN_HDR) /* octets de texte par bloc */

/* À appeler tout au début de main(), avant la première trace : reprend les lignes restées en mémoire
 * vive au redémarrage précédent, ou repart d'un tampon vide. */
void journal_early_init(void);

/* Dépose une ligne : « <tag>: <texte> ». `tag` peut être NULL (le texte le porte déjà). */
void journal_put(uint8_t source, uint8_t level, const char *tag, const char *text);
/* La même, pour une ligne produite il y a `age_ms` (traces du module, qui arrivent par paquets) */
void journal_put_aged(uint8_t source, uint8_t level, const char *text, uint32_t age_ms);

/* Lance la tâche qui range les lignes en flash. Une fois la flash externe prête (sons_init). */
void journal_start(void);
/* Range tout de suite ce qui attend, en `ms` au plus : avant une veille ou un redémarrage voulu.
 * Depuis une tâche seulement ; sans effet ailleurs. */
void journal_sync(uint32_t ms);

/* --- lecture, par la tâche de liaison ---------------------------------------------------------- */

typedef struct {
    uint32_t first, last;   /* numéros du plus ancien et du plus récent bloc ; 0 et 0 : journal vide */
    uint32_t fill;          /* octets de texte dans le plus récent */
} journal_state_t;

/* false : pas de journal en flash (elle ne répond pas, ou la tâche n'a pas encore fini de la lire) */
bool journal_state(journal_state_t *s);

/* Lit jusqu'à `max` octets du bloc `seq` à partir de la position `off` (paire). `*len` : longueur
 * actuelle du texte du bloc. Retourne le nombre d'octets lus (0 : rien après `off`), JRN_ABSENT si le
 * bloc n'existe pas ou plus, JRN_BUSY si la flash est occupée (à redemander). `buf` : `max` + 1 octets. */
#define JRN_ABSENT (-1)
#define JRN_BUSY (-2)
int journal_read(uint32_t seq, uint32_t off, uint8_t *buf, uint32_t max, uint32_t *len);

/* Compteurs, pour l'état rendu à la page et la console */
typedef struct {
    uint32_t lines;         /* lignes écrites en flash depuis le démarrage */
    uint32_t dropped;       /* lignes perdues : tampon plein */
    uint32_t limited;       /* lignes écartées : trop de traces à la fois */
    uint32_t recovered;     /* lignes retrouvées en mémoire vive au démarrage */
    uint32_t flash_errors;
    bool flash;             /* la flash est utilisée */
} journal_stats_t;
void journal_stats(journal_stats_t *s);

#endif
