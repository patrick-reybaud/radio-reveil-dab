#!/usr/bin/env python3
"""Essai du toucher : l'interface réelle, dans le simulateur, sous un doigt qui appuie ou qui glisse.

    test_touch.py <radio_sim> [texte]       # texte : seulement les cas dont le nom le contient

Un bouton n'agit que si le doigt s'y pose et s'y lève. Chaque cas lance une capture (SIM_TAP) et lit
la ligne « toucher : » de SIM_DEBUG. Le simulateur tourne en temps réel : quatre cas à la fois.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

RADIO, STANDBY, RINGING, STATIONS, ALARMS, ALARM_EDIT, SETTINGS, SCAN, REPLAY, EPISODES = range(10)

# (ce qu'on vérifie, écran de départ, trajet du doigt, résultat attendu)
CASES = [
    ("bouton : appui franc", "radio", "709,432", dict(ecran=SETTINGS, sons=1)),
    ("bouton : le doigt sort", "radio", "709,432>709,250", dict(ecran=RADIO)),
    ("bouton : sort, puis revient", "radio", "709,432>709,250>709,432", dict(ecran=RADIO)),
    ("bouton : tremble au bord", "radio", "709,400>709,376", dict(ecran=SETTINGS)),
    ("bouton : glisse sur le voisin", "radio", "554,432>709,432", dict(ecran=RADIO, fenetre=0, sons=1)),
    ("du vide vers un bouton", "radio", "399,338>399,432", dict(ecran=RADIO, sons=0)),   # entre deux présélections
    ("présélection : appui franc", "radio", "334,340", dict(sid="F202")),
    ("présélection : le doigt sort", "radio", "334,340+60>334,260", dict(sid="F201")),
    ("présélection : appui long", "radio", "334,340+600", dict(presel3="F201", sid="F201")),
    ("présélection : sort et reste posé", "radio", "334,340>334,200+600", dict(presel3="F202", sid="F201")),
    ("curseur : suivi hors de sa barre", "radio", "664,37>740,200", dict(volume=range(60, 91))),
    ("croix d'une fenêtre : appui franc", "fx", "764,32", dict(fenetre=0)),
    ("croix d'une fenêtre : le doigt sort", "fx", "764,32>500,390", dict(fenetre=1)),
    ("interrupteur : appui franc", "settings_sound", "740,292", dict(muet=1)),
    ("interrupteur : glissé en travers", "settings_sound", "760,292>650,292", dict(muet=1)),
    ("interrupteur : le doigt sort", "settings_sound", "740,292>740,430", dict(muet=0)),
    ("menu déroulant : option choisie", "settings_sound", "590,360;560,300", dict(sonnerie=4)),
    ("menu déroulant : d'une option à l'autre", "settings_sound", "590,360;560,300>560,171", dict(sonnerie=1)),
    ("menu déroulant : le doigt sort de la liste", "settings_sound", "590,360;560,300>250,300", dict(sonnerie=3)),
    ("menu déroulant : ouverture annulée", "settings_sound", "590,360>300,440;560,300", dict(sonnerie=3)),
    ("onglet : le doigt sort", "settings", "90,213>500,440;590,360;560,300", dict(sonnerie=3)),
    ("liste : choix", "stations", "300,200", dict(ecran=RADIO, sons=1)),
    ("liste : choix, le doigt dérive", "stations", "300,200>340,203", dict(ecran=RADIO, sons=1)),
    ("bouton : appui long, puis le doigt sort", "radio", "709,432+600>709,250", dict(ecran=RADIO)),
    ("liste : défilement", "stations", "300,300>300,120", dict(ecran=STATIONS, sons=0, sid="F201")),
    ("liste : appui long", "stations", "300,200+600", dict(ecran=STATIONS, fenetre=1, sons=1)),
    ("bouton dans une liste : appui franc", "replay", "748,100", dict(ecran=EPISODES)),
    ("bouton dans une liste : le doigt sort", "replay", "748,100>500,100", dict(ecran=REPLAY)),
    ("carte de réveil : appui franc", "alarms", "200,200", dict(ecran=ALARM_EDIT)),
    ("carte de réveil : glisse sur la voisine", "alarms", "200,200>600,200", dict(ecran=ALARMS)),
    ("carte : son interrupteur", "alarms", "340,122", dict(ecran=ALARMS, reveil1=1)),
    ("carte : interrupteur quitté", "alarms", "340,122>340,240", dict(ecran=ALARMS, reveil1=0)),
    ("sonnerie : snooze", "ringing", "400,200>300,260", dict(mode=1)),
    ("sonnerie : de snooze à arrêter", "ringing", "400,250>400,430", dict(mode=2)),
    ("veille : le fond montre les menus", "standby", "400,200>600,250;708,432", dict(ecran=SETTINGS)),
]


def run(sim, case):
    name, screen, path, want = case
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, SIM_DEBUG="1", SIM_SID="F201", SIM_LIVE="1", SIM_TAP=path, RADIO_SIM_DIR=d)
        r = subprocess.run([sim, "--screenshot", screen, os.path.join(d, "f.png")], env=env, timeout=60,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    m = re.search(r"^toucher : (.*)$", r.stderr, re.M)
    if not m:
        return name, f"pas de réponse du simulateur (code {r.returncode})"
    got = dict(kv.split("=") for kv in m[1].split())
    bad = []
    for k, w in want.items():
        v = got[k] if isinstance(w, str) else int(got[k])
        if (v not in w) if isinstance(w, range) else v != w:
            bad.append(f"{k} = {v}, attendu {w}")
    return name, ", ".join(bad)


def main():
    cases = [c for c in CASES if len(sys.argv) < 3 or sys.argv[2] in c[0]]
    with ThreadPoolExecutor(4) as ex:
        results = list(ex.map(lambda c: run(sys.argv[1], c), cases))
    bad = [(n, why) for n, why in results if why]
    for n, why in bad:
        print(f"ÉCHEC {n} : {why}")
    print(f"toucher : {len(results) - len(bad)} cas sur {len(results)}")
    return bool(bad)


sys.exit(main())
