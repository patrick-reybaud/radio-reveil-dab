/* Déclaration d'un bug, côté module : la logique, sans rien d'ESP-IDF (essayée sur Mac par tests/bug).
 *
 * Trois choses :
 *   - le titre du bug, que la radio envoie en plusieurs messages ;
 *   - le texte d'un ticket GitHub, écrit dans un tampon sous la forme que l'API attend (JSON) ;
 *   - le choix des lignes du journal du poste qui y vont, lues par morceaux chez la radio.
 * Le reste (jeton, Wi-Fi, envoi à GitHub) est dans bug.c.
 *
 * Le titre : un message de la liaison porte 47 caractères au plus, un titre en fait jusqu'à 80.
 *
 *   BUG T <début>            commence un titre (BUGCAT_PART_MAX octets au plus par message)
 *   BUG + <suite>            suite du titre
 *   BUG GO <n> <crc>         fin : longueur du titre, CRC-16 (en hexadécimal)
 *
 * Un message peut se perdre : c'est « BUG GO » qui le révèle, et rien n'est alors déclaré. La radio
 * recommence depuis « BUG T ».
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "jrncat.h"

/* ---------------------------------------------------------------- titre */

#define BUGCAT_TITLE_MAX 80
#define BUGCAT_PART_MAX 40

typedef struct {
    bool open;                      /* « BUG T » reçu, la suite est attendue */
    char title[BUGCAT_TITLE_MAX + 1];
} bugcat_title_t;

typedef enum {
    BUGCAT_NOT_MINE,                /* pas une commande « BUG » */
    BUGCAT_MORE,                    /* prise, la suite est attendue */
    BUGCAT_GO,                      /* complet et vérifié : le titre est à déclarer */
    BUGCAT_BAD,                     /* refusée : *why dit pourquoi, rien n'est gardé */
} bugcat_result_t;

bugcat_result_t bugcat_command(bugcat_title_t *t, const char *cmd, const char **why);

/* ---------------------------------------------------------------- texte d'un ticket */

/* Un document JSON en cours d'écriture. `text` compte les octets du texte tel que GitHub le lira,
 * sans les protections du JSON : un message de ticket en porte 65 536 au plus. */
#define BUGCAT_BODY_MAX 65000u
typedef struct {
    char *buf;
    size_t cap, len;
    uint32_t text;
    bool over;                      /* quelque chose n'a pas tenu : le document n'est pas à envoyer */
} bugcat_doc_t;

void bugcat_doc_begin(bugcat_doc_t *d, char *buf, size_t cap);
/* Syntaxe JSON, telle quelle : accolades, noms des champs, guillemets */
void bugcat_doc_json(bugcat_doc_t *d, const char *syntax);
/* Texte à l'intérieur d'une chaîne JSON : protégé, et rendu lisible par GitHub quoi qu'il contienne
 * (un octet qui n'est pas de l'UTF-8 devient « ? », un caractère de commande une espace) */
void bugcat_doc_text(bugcat_doc_t *d, const char *text);
void bugcat_doc_textf(bugcat_doc_t *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* État du poste, tel que traces_etat() le rend ({"clé":"valeur",…}) : une ligne « - Libellé : valeur »
 * par élément. Le nom du téléphone et celui de l'enceinte n'y vont pas : le ticket est public. */
void bugcat_doc_etat(bugcat_doc_t *d, const char *json);
/* Valeur d'une clé de cet état, copiée dans `out` ; false si elle n'y est pas */
bool bugcat_etat_value(const char *json, const char *key, char *out, size_t size);

/* Les messages d'un ticket. Chacun s'écrit en trois temps : son début, les lignes du journal
 * (bugcat_log_…), sa fin.
 *
 * bugcat_issue_begin : le ticket. `etat` : l'état du poste rendu par traces_etat(), ou NULL si la
 * radio ne l'a pas donné ; `module` : des lignes « - Libellé : valeur » sur le module ; `note` : ce
 * qu'est le journal qui suit. bugcat_comment_begin : le commentaire `k` sur `n`, pour la suite du
 * journal, plus ancienne. bugcat_doc_end : ferme le journal, en dit le nombre de lignes et les dates,
 * et ferme le document ; false s'il n'a pas tenu dans son tampon (il n'est alors pas à envoyer). */
#define BUGCAT_MARK "<!-- bug déclaré depuis le poste -->"     /* première ligne du ticket */
struct bugcat_log;
void bugcat_issue_begin(bugcat_doc_t *d, const char *title, const char *etat, const char *module, const char *note);
void bugcat_comment_begin(bugcat_doc_t *d, int k, int n);
bool bugcat_doc_end(bugcat_doc_t *d, const struct bugcat_log *l);

/* ---------------------------------------------------------------- journal */

/* Le journal dans un ticket : des lignes entières, les plus récentes en bas. Ce qui désigne la maison,
 * ses occupants ou ses voisins est masqué :
 *   - la fin des adresses MAC (celle d'une box situe une adresse postale) ;
 *   - les noms que portent certaines lignes, reconnues à leur forme : réseaux Wi-Fi vus par une
 *     recherche ou réglés un jour, appareils Bluetooth vus ou reliés, titres joués depuis un téléphone
 *     (la liste est dans bugcat.c ; une trace nouvelle qui porte un tel nom doit y être ajoutée) ;
 *   - et, partout ailleurs, jusqu'à BUGCAT_MASKS mots donnés par l'appelant (nom du réseau Wi-Fi, du
 *     téléphone et de l'enceinte du moment). */
#define BUGCAT_LINE 400u            /* une ligne plus longue est coupée là, sa suite n'est pas écrite */
#define BUGCAT_MASKS 3
typedef struct bugcat_log {
    bugcat_doc_t *doc;
    uint32_t max;                   /* octets de texte du document à ne pas dépasser */
    uint32_t keep;                  /* octets du tampon à laisser libres pour la fin du document */
    struct {
        const char *word, *shown;
    } mask[BUGCAT_MASKS];
    char line[BUGCAT_LINE + 1];
    uint32_t n;
    bool skipping;                  /* la ligne en cours n'a pas son début : elle n'est pas écrite */
    uint32_t lines, dropped;        /* lignes écrites ; lignes qui n'ont pas tenu */
    char first[20], last[20];       /* date et heure de la première et de la dernière ligne datée */
} bugcat_log_t;

/* `skip_first` : les octets donnés commencent au milieu d'une ligne */
void bugcat_log_begin(bugcat_log_t *l, bugcat_doc_t *d, uint32_t max, uint32_t keep, bool skip_first);
/* Mot à masquer partout où il paraît, remplacé par `shown`. Sans effet s'il a moins de 4 octets. Les
 * deux chaînes doivent rester valables jusqu'à bugcat_log_end(). */
void bugcat_log_mask(bugcat_log_t *l, const char *word, const char *shown);
void bugcat_log_feed(bugcat_log_t *l, const uint8_t *p, size_t n);
/* Des octets manquent ici : la ligne en cours est abandonnée, et le trou est signalé */
void bugcat_log_gap(bugcat_log_t *l);
/* Fin des octets : la dernière ligne est écrite même sans retour à la ligne */
void bugcat_log_end(bugcat_log_t *l);

/* Octets de texte du journal décrit par `s` (0 s'il n'y en a pas). Une position dans le journal se
 * compte en octets depuis le début de son plus ancien bloc. */
uint32_t bugcat_total(const jrncat_state_t *s);

/* Découpage du journal entre les messages d'un ticket : le message 0 (le ticket lui-même) porte les
 * `first` derniers octets, les suivants (ses commentaires) `next` octets chacun, de plus en plus
 * anciens. Donne les positions [*a, *b) du message `k` ; false s'il n'y a plus rien pour lui. */
bool bugcat_part(uint32_t total, uint32_t first, uint32_t next, int k, uint32_t *a, uint32_t *b);
/* Nombre de messages qu'il faudra, BUGCAT_PARTS au plus */
int bugcat_parts(uint32_t total, uint32_t first, uint32_t next);

/* Tailles retenues. Avec la mémoire externe : 56 Ko de journal dans le ticket et 60 Ko dans chacun de
 * ses trois commentaires, soit les 236 derniers Ko (plusieurs jours d'usage courant). Sans elle, un
 * seul message de 8 Ko. */
#define BUGCAT_PARTS 4
#define BUGCAT_PART0 56000u
#define BUGCAT_PARTN 60000u
#define BUGCAT_DOC_CAP (72u * 1024u)
#define BUGCAT_SMALL_PART 8000u
#define BUGCAT_SMALL_CAP (12u * 1024u)
#define BUGCAT_END_KEEP 512u        /* place gardée pour bugcat_doc_end() */

typedef enum { BUGCAT_RD_OK, BUGCAT_RD_ABSENT, BUGCAT_RD_SILENT } bugcat_rd_t;
/* Lit le bloc `seq` du journal à partir de la position paire `off` : jusqu'à `cap` octets dans `buf`,
 * `*got` reçus (0 : rien après `off`). ABSENT : le bloc n'existe plus ; SILENT : la radio ne répond pas. */
typedef bugcat_rd_t (*bugcat_read_t)(void *ctx, uint32_t seq, uint32_t off, uint8_t *buf, uint32_t cap, uint32_t *got);

/* Écrit dans le document les lignes du journal entre les positions `a` et `b` (bugcat_part), lues par
 * `rd`. Les lignes à cheval sur `a` ou sur `b` ne sont ni perdues ni doublées d'un message à l'autre :
 * chacun commence après le premier retour à la ligne à partir de a - 2 et finit sur le premier à
 * partir de b - 2. Le dernier message (b au bout du journal) va jusqu'à la dernière ligne écrite
 * entre-temps. À appeler entre bugcat_log_begin() et bugcat_log_end(). Retourne false si la radio a
 * cessé de répondre : ce qui a été lu est écrit. */
bool bugcat_log_range(bugcat_log_t *l, const jrncat_state_t *s, uint32_t a, uint32_t b, bugcat_read_t rd, void *ctx,
                      uint8_t *buf, uint32_t cap);
