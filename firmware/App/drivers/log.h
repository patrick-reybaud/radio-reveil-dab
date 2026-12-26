/* Traces : sur le port série virtuel du ST-LINK (USART1, 115200 bauds) et dans le journal du poste
 * (storage/journal.h), qui se lit par la page de configuration. */
#ifndef LOG_H
#define LOG_H

#include <stdio.h>

void log_init(void);
/* L'horloge des bus a changé : le débit de la console en dépend */
void log_retime(void);

/* Niveaux : les trois premiers vont dans le journal (ce sont ceux de journal.h), le dernier ne sort
 * que sur le port série. */
enum { LOG_ERROR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3 };

/* Préfixe l'heure système (ms) et le module. Utilisable depuis n'importe quelle tâche, et depuis une
 * interruption ou une faute (sans verrou alors). */
void log_write(int level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

/* Caractère reçu sur la console, -1 si aucun (non bloquant) */
int log_getc(void);

#define LOG(tag, ...) log_write(LOG_INFO, tag, __VA_ARGS__)
#define LOGW(tag, ...) log_write(LOG_WARN, tag, __VA_ARGS__)   /* anomalie dont le poste se remet */
#define LOGE(tag, ...) log_write(LOG_ERROR, tag, __VA_ARGS__)  /* défaut : quelque chose ne marche pas */
#define LOGD(tag, ...) log_write(LOG_DEBUG, tag, __VA_ARGS__)  /* mise au point : port série seulement */

#endif
