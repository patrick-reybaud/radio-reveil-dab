/* Sons de l'utilisateur, vus du module : la logique seule, sans ESP-IDF.
 *
 * Les fichiers MP3 déposés dans la page de configuration sont rangés par la radio, qui les fait
 * sonner (firmware/App/audio/sons.h : messages de la liaison, tailles). Le module ne garde rien : il
 * passe les fichiers, et demande à la radio la liste de ce qu'elle a pour la montrer dans la page.
 * Ici : le nom donné à un fichier, la liste reçue de la radio, sa mise en JSON pour la page, et les
 * phrases des refus. Le reste (serveur web, liaison) est dans update.c. Essai : make -C tests/sons.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SONSCAT_MAX 16
#define SONSCAT_NAME 31         /* zéro final compris : SON_NAME_MAX de la radio */

typedef struct {
    int n;                      /* fichiers */
    int slots;                  /* emplacements du poste, 0 si sa mémoire ne répond pas */
    uint32_t max_bytes;         /* taille maximale d'un fichier */
    struct {
        int slot;
        uint32_t size;
        char name[SONSCAT_NAME];
    } it[SONSCAT_MAX];
} sonscat_t;

typedef enum {
    SONSCAT_NOT_MINE,           /* pas une commande « SON » */
    SONSCAT_MORE,               /* ligne de liste prise, la suite est attendue */
    SONSCAT_LIST_DONE,          /* « SON FIN » : la liste est complète */
    SONSCAT_DEL_OK,             /* suppression faite, *slot dit laquelle */
    SONSCAT_DEL_ERR,
} sonscat_result_t;

/* Réponse de la radio. `list` se remplit au fil des lignes « SON = … » ; à SONSCAT_LIST_DONE elle
 * est complète : à recopier, puis à remettre à zéro pour la suivante. */
sonscat_result_t sonscat_command(sonscat_t *list, const char *cmd, int *slot);

/* Liste en JSON pour la page ; `ok` faux : la radio n'a pas répondu. Retourne la longueur écrite. */
size_t sonscat_json(const sonscat_t *list, bool ok, char *buf, size_t size);

bool sonscat_name_taken(const sonscat_t *list, const char *name);

/* Nom de fichier, tel que le navigateur le donne, en nom affichable par la radio : sans extension,
 * réduit aux caractères de ses polices (latin et latin étendu), SONSCAT_NAME - 1 octets au plus sans
 * couper un caractère. `out` fait SONSCAT_NAME octets. */
void sonscat_clean_name(const char *in, char *out);

/* Décode les « %XX » et les « + » d'un paramètre d'adresse. Retourne la longueur écrite. */
size_t sonscat_url_decode(const char *in, char *out, size_t size);

/* Refus de la radio (ce qui suit « FILE ERR ») en phrase pour la page */
const char *sonscat_error_text(const char *cause);
