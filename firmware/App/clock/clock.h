/* Horloge système : UTC (RTC sur la carte), heure locale Europe/Paris. */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* Secondes UTC depuis 1970 (le RTC compte en UTC). */
int64_t clock_utc(void);
/* Heure locale (Europe/Paris) de l'instant UTC donné. */
void clock_local(int64_t utc, struct tm *out);
/* Raccourci : heure locale actuelle. */
void clock_now(struct tm *out);
/* Règle l'horloge (source DAB ou réglage manuel). */
void clock_set_utc(int64_t utc, uint16_t ms, bool from_dab);
/* Réglage manuel en heure locale. */
void clock_set_local(const struct tm *local);
bool clock_is_set(void);            /* false après une coupure tant que rien n'a réglé l'heure */
int64_t clock_last_dab_sync(void);  /* UTC du dernier réglage par le DAB, 0 si jamais */

/* tz_europe.c : décalage UTC → Paris (secondes) pour un instant UTC donné. */
int32_t tz_paris_offset(int64_t utc);
/* Conversion locale → UTC (ambiguïté d'octobre : première occurrence). */
int64_t tz_paris_to_utc(const struct tm *local);

#endif
