#!/usr/bin/env python3
"""Relit les états rendus par tele.c (tests/tel/build/docs/tel_*.json) comme le fera la page : du JSON strict,
en UTF-8 strict, avec les champs qu'elle lit."""
import json
import pathlib
import sys

docs = sorted(pathlib.Path(sys.argv[1]).glob("tel_*.json"))
fails = checks = 0
for path in docs:
    raw = path.read_bytes()
    checks += 1
    try:
        d = json.loads(raw.decode("utf-8", errors="strict"))
    except Exception as e:  # noqa: BLE001
        fails += 1
        print(f"ÉCHEC {path.name} : {e}")
        continue
    ok = isinstance(d, dict) and isinstance(d.get("etat"), bool)
    if ok and d["etat"]:
        ok = all(isinstance(d.get(k), int) for k in ("age", "mode", "vol", "max", "n")) and all(
            isinstance(d.get(k), str) for k in ("sig", "sid", "src", "nom", "texte"))
        if ok and "stations" in d:
            ok = (isinstance(d["presets"], list) and len(d["presets"]) == 8 and all(set(p) == {"k", "nom"} for p in d["presets"])
                  and all(set(s) == {"sid", "nom"} and int(s["sid"], 16) > 0 for s in d["stations"]))
    checks += 1
    if not ok:
        fails += 1
        print(f"ÉCHEC {path.name} : champs inattendus")
    checks += 1
    if any(b < 0x20 for b in raw):       # tel que le module l'a rendu : aucun caractère de commande, même protégé à moitié
        fails += 1
        print(f"ÉCHEC {path.name} : caractère de commande")
print(f"états relus : {len(docs)} documents, {checks} contrôles, {fails} échec(s)")
sys.exit(1 if fails or not docs else 0)
