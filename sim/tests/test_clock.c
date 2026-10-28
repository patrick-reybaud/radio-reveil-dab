/* Vérifie tz_europe.c contre zoneinfo (vecteurs lus sur l'entrée standard). */
#include <stdio.h>

#include "clock.h"

/* Fournis par la plateforme, inutilisés ici */
int64_t clock_utc(void) { return 0; }
void clock_set_utc(int64_t utc, uint16_t ms, bool from_dab) { (void)utc; (void)ms; (void)from_dab; }

int main(void)
{
    char kind;
    int n = 0, bad = 0;
    while (scanf(" %c", &kind) == 1) {
        if (kind == 'O') {
            long long utc;
            int off, y, mo, d, h, mi, s, wd;
            if (scanf("%lld %d %d %d %d %d %d %d %d", &utc, &off, &y, &mo, &d, &h, &mi, &s, &wd) != 9)
                return 2;
            struct tm t;
            clock_local(utc, &t);
            int got = tz_paris_offset(utc);
            if (got != off || t.tm_year + 1900 != y || t.tm_mon + 1 != mo || t.tm_mday != d
                || t.tm_hour != h || t.tm_min != mi || t.tm_sec != s || t.tm_wday != wd
                || t.tm_isdst != (off == 7200)) {
                if (bad++ < 10)
                    printf("ÉCHEC O %lld : décalage %d (attendu %d), %04d-%02d-%02d %02d:%02d:%02d j%d\n",
                           utc, got, off, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour,
                           t.tm_min, t.tm_sec, t.tm_wday);
            }
        } else if (kind == 'L') {
            int y, mo, d, h, mi;
            long long want;
            if (scanf("%d %d %d %d %d %lld", &y, &mo, &d, &h, &mi, &want) != 6)
                return 2;
            struct tm t = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi };
            long long got = tz_paris_to_utc(&t);
            if (got != want && bad++ < 10)
                printf("ÉCHEC L %04d-%02d-%02d %02d:%02d : %lld (attendu %lld)\n", y, mo, d, h, mi, got, want);
        } else {
            return 2;
        }
        n++;
    }
    printf("%d vecteurs, %d échecs\n", n, bad);
    return bad || n < 100;
}
