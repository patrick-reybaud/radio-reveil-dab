#!/usr/bin/env python3
"""Donne au poste la clé de l'Open API de Radio France (écoute en replay), sans l'afficher.

  dab_test/.venv/bin/python tools/replay_key.py [-p port]

La clé est lue dans .radiofrance_local, à la racine du projet (fichier exclu de git). Elle passe
par la console de la radio, qui la transmet au modem ; le modem la garde dans sa mémoire. À faire
une fois, poste allumé, puis après un effacement complet de la mémoire du modem.
"""
import argparse
import glob
import pathlib
import re
import sys
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("-p", "--port")
args = ap.parse_args()

path = pathlib.Path(__file__).resolve().parent.parent / ".radiofrance_local"
key = path.read_text().strip() if path.exists() else ""
if not re.fullmatch(r"[0-9A-Za-z-]{16,40}", key):
    sys.exit(f"Pas de clé lisible dans {path}")
ports = [args.port] if args.port else sorted(glob.glob("/dev/cu.usbmodem*"))
if not ports:
    sys.exit("Radio absente : branchez-la au Mac par le port ST-LINK.")

with serial.Serial(ports[0], 115200, timeout=0.2) as s:
    s.reset_input_buffer()
    s.write(b"replay key " + key.encode() + b"\r")
    seen, t0 = "", time.time()
    while time.time() - t0 < 6:
        seen += s.read(4096).decode("utf-8", "replace").replace(key, "…")
        if "ERR RP KEY" in seen or "modem absent" in seen:
            sys.exit("Échec : " + seen.strip().splitlines()[-1])
        if "RP KEY OK" in seen:
            print("Clé enregistrée par le modem.")
            sys.exit(0)
sys.exit("Pas de réponse. La radio est-elle allumée (pas en veille) et le modem relié ?\n" + seen[-400:])
