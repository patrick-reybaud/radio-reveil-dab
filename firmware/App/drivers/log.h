/* Traces sur le port série virtuel du ST-LINK (USART1, 115200 bauds). */
#ifndef LOG_H
#define LOG_H

#include <stdio.h>

void log_init(void);
/* Préfixe l'heure système (ms) et le module. Utilisable depuis n'importe quelle tâche. */
void log_printf(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Caractère reçu sur la console, -1 si aucun (non bloquant) */
int log_getc(void);

#define LOG(tag, ...) log_printf(tag, __VA_ARGS__)

#endif
