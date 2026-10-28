#!/usr/bin/env python3
"""Vecteurs de test Europe/Paris (zoneinfo) pour tests/test_clock.c.

  O <utc> <décalage s> <a> <m> <j> <h> <min> <s> <jour semaine 0=dim>
  L <a> <m> <j> <h> <min> <utc attendu>       (heure locale -> UTC, 1re occurrence)
"""
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

PARIS = ZoneInfo("Europe/Paris")

def offset_line(utc):
    loc = datetime.fromtimestamp(utc, timezone.utc).astimezone(PARIS)
    off = int(loc.utcoffset().total_seconds())
    print(f"O {utc} {off} {loc.year} {loc.month} {loc.day} {loc.hour} {loc.minute} {loc.second} {(loc.weekday() + 1) % 7}")

# Autour de chaque changement d'heure 2025-2028, à la minute près
for year in range(2025, 2029):
    for month in (3, 10):
        last = max(d for d in range(25, 32) if datetime(year, month, d).weekday() == 6)
        t0 = int(datetime(year, month, last, 1, 0, tzinfo=timezone.utc).timestamp())
        for dt in range(-7200, 7201, 60):
            offset_line(t0 + dt)
        offset_line(t0 - 1)
        offset_line(t0)
# Échantillon régulier sur deux ans, et dates anciennes / lointaines
start = int(datetime(2026, 1, 1, tzinfo=timezone.utc).timestamp())
for t in range(start, start + 2 * 366 * 86400, 86400 * 3 + 3607):
    offset_line(t)
for t in (0, 951782400, 4102444799, 1772323200):
    offset_line(t)

# Local -> UTC (hors trou de mars, où la convention est « décalé d'une heure »)
for year in (2026, 2027):
    for month in range(1, 13):
        for day in (1, 15, 25, 26, 27, 28, 29, 30, 31):
            for hour in (0, 1, 2, 3, 6, 23):
                try:
                    naive = datetime(year, month, day, hour, 30)
                except ValueError:
                    continue
                loc = naive.replace(tzinfo=PARIS, fold=0)
                # trou de mars : heure inexistante, zoneinfo ne fait pas d'aller-retour
                if loc.astimezone(timezone.utc).astimezone(PARIS).replace(tzinfo=None) != naive:
                    continue
                print(f"L {year} {month} {day} {hour} 30 {int(loc.timestamp())}")
