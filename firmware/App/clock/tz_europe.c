/* Heure locale Europe/Paris (règles UE) et conversions calendaires, sans dépendre de la libc.
 *
 * CET = UTC+1 ; CEST = UTC+2 du dernier dimanche de mars 01:00 UTC au dernier dimanche
 * d'octobre 01:00 UTC. clock_utc() et clock_set_utc() sont fournis par la plateforme.
 */
#include "clock.h"

/* Jours depuis le 1970-01-01 (algorithmes de H. Hinnant). */
static int64_t days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static int weekday(int64_t days)   /* 0 = dimanche */
{
    return (int)(((days % 7) + 11) % 7);
}

static int64_t floor_div(int64_t a, int64_t b)
{
    return a / b - (a % b != 0 && (a < 0) != (b < 0));
}

static int64_t last_sunday(int y, int m)    /* mars et octobre ont 31 jours */
{
    int64_t last = days_from_civil(y, m, 31);
    return last - weekday(last);
}

int32_t tz_paris_offset(int64_t utc)
{
    int y, m, d;
    civil_from_days(floor_div(utc, 86400), &y, &m, &d);
    int64_t start = last_sunday(y, 3) * 86400 + 3600;
    int64_t end = last_sunday(y, 10) * 86400 + 3600;
    return utc >= start && utc < end ? 7200 : 3600;
}

static int64_t civil_seconds(const struct tm *t)
{
    int64_t y = t->tm_year + 1900 + floor_div(t->tm_mon, 12);
    int mon = (int)(t->tm_mon - floor_div(t->tm_mon, 12) * 12);
    return days_from_civil(y, mon + 1, 1) * 86400 + (int64_t)(t->tm_mday - 1) * 86400
        + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec;
}

int64_t tz_paris_to_utc(const struct tm *local)
{
    int64_t l = civil_seconds(local);
    int64_t summer = l - 7200, winter = l - 3600;
    if (tz_paris_offset(summer) == 7200)
        return summer;      /* heure d'été, ou première occurrence en octobre */
    return winter;          /* heure d'hiver ; trou de mars : décalé d'une heure */
}

void clock_local(int64_t utc, struct tm *out)
{
    int32_t off = tz_paris_offset(utc);
    int64_t l = utc + off;
    int64_t days = floor_div(l, 86400);
    int64_t secs = l - days * 86400;
    int y, m, d;
    civil_from_days(days, &y, &m, &d);
    out->tm_year = y - 1900;
    out->tm_mon = m - 1;
    out->tm_mday = d;
    out->tm_hour = (int)(secs / 3600);
    out->tm_min = (int)(secs / 60 % 60);
    out->tm_sec = (int)(secs % 60);
    out->tm_wday = weekday(days);
    out->tm_yday = (int)(days - days_from_civil(y, 1, 1));
    out->tm_isdst = off == 7200;
}

void clock_now(struct tm *out)
{
    clock_local(clock_utc(), out);
}

void clock_set_local(const struct tm *local)
{
    clock_set_utc(tz_paris_to_utc(local), 0, false);
}
