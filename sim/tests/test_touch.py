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
REPOS = dict(SIM_REPOS="2000")    # après les gestes, l'écran est laissé tranquille ce temps-là (ms)

# (ce qu'on vérifie, écran de départ, trajet du doigt, résultat attendu[, variables du simulateur en plus])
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
    # Molette du volume : 3 points de course par pas, d'où que parte le doigt ; départ à 30, maximum 90
    ("molette : un toucher ne change rien", "radio", "700,36", dict(volume=30, sons=0)),
    ("molette : un doigt qui tremble ne change rien", "radio", "700,36>704,38>699,35>703,36", dict(volume=30)),
    ("molette : vers la droite, le son monte", "radio", "620,36>680,36", dict(volume=50, sons=0)),
    ("molette : vers la gauche, il baisse", "radio", "760,36>700,36", dict(volume=10)),
    ("molette : même geste, autre départ", "radio", "600,50>660,20", dict(volume=50)),
    ("molette : suivie hors de sa zone", "radio", "664,37>740,200", dict(volume=range(54, 57))),
    ("molette : aller et retour", "radio", "620,36>710,36>650,36", dict(volume=40)),
    ("molette : butée haute", "radio", "600,36>795,36;600,36>795,36", dict(volume=90, ampli=1)),
    ("molette : après la butée, le retour répond aussitôt", "radio", "600,36>795,36;600,36>795,36+120>780,36", dict(volume=85)),
    ("molette : avant le cran, l'ampli reste", "radio", "780,36>693,36>685,36", dict(volume=1, ampli=1)),
    ("molette : le cran franchi, ampli coupé", "radio", "780,36>693,36>675,36", dict(volume=0, ampli=0)),
    ("molette : butée basse", "radio", "780,36>580,36;780,36>580,36", dict(volume=0, ampli=0)),
    ("molette : remonter de peu ne rallume pas", "radio", "780,36>675,36;600,36>610,36", dict(volume=0, ampli=0)),
    ("molette : remonter franchit le cran", "radio", "780,36>675,36;600,36>620,36", dict(volume=3, ampli=1)),
    ("molette à zéro : les touches se taisent", "radio", "780,36>580,36;709,432", dict(ecran=SETTINGS, sons=0, volume=0)),
    ("réglage du seuil : plus", "settings_sound", "750,208;750,208;750,208", dict(seuil=4, volume=30)),
    # 30 → seuil 35 refusé (30 au plus) ; à 30 le volume 30 reste audible ; un volume plus bas serait coupé
    ("réglage du seuil : au plus haut", "settings_sound", ";".join(["750,208"] * 16), dict(seuil=30, volume=30, ampli=1)),
    ("réglage du seuil : moins, jamais", "settings_sound", "614,208", dict(seuil=255)),
    ("croix d'une fenêtre : appui franc", "fx", "764,32", dict(fenetre=0)),
    ("croix d'une fenêtre : le doigt sort", "fx", "764,32>500,390", dict(fenetre=1)),
    ("interrupteur : appui franc", "settings_sound", "740,354", dict(muet=1)),
    ("interrupteur : glissé en travers", "settings_sound", "760,354>650,354", dict(muet=1)),
    ("interrupteur : le doigt sort", "settings_sound", "740,354>740,470", dict(muet=0)),
    ("menu déroulant : option choisie", "settings_sound", "590,412;560,352", dict(sonnerie=4)),
    ("menu déroulant : d'une option à l'autre", "settings_sound", "590,412;560,352>560,223", dict(sonnerie=1)),
    ("menu déroulant : le doigt sort de la liste", "settings_sound", "590,412;560,352>250,352", dict(sonnerie=3)),
    ("menu déroulant : ouverture annulée", "settings_sound", "590,412>300,470;560,352", dict(sonnerie=3)),
    ("onglet : le doigt sort", "settings", "90,213>500,440;590,412;560,352", dict(sonnerie=3)),
    # Curseurs (ui_slider.c), sur celui du volume maximal : piste de x = 232 à 748, à y = 134, de 10 à 100,
    # soit 5,7 points par cran ; au départ 90, poignée centrée en x = 690 et large de 56 points
    ("curseur : toucher sa poignée ne change rien", "settings_sound", "690,134", dict(vmax=90)),
    ("curseur : même touchée par le bord", "settings_sound", "712,140", dict(vmax=90)),
    ("curseur : par le bord, d'un seul cran", "settings_sound", "710,134>704,134+200", dict(vmax=89)),
    ("curseur : par le bord, un cran vers le haut", "settings_sound", "672,128>678,128+200", dict(vmax=91)),
    ("curseur : glissé loin par la poignée", "settings_sound", "690,134>500,134+200", dict(vmax=57)),
    ("curseur : tenu, il suit un geste penché", "settings_sound", "690,134>600,210+200", dict(vmax=74)),
    ("curseur : aller et retour", "settings_sound", "700,134>500,134>700,134+200", dict(vmax=90)),
    ("curseur : le doigt glisse en se levant", "settings_sound", "690,134>503,134+200>507,136", dict(vmax=57)),
    ("curseur : un geste qui continue est gardé", "settings_sound", "690,134>503,134+200>540,134", dict(vmax=64)),
    ("curseur : toucher la piste y amène la poignée", "settings_sound", "400,134", dict(vmax=39)),
    ("curseur : glisser depuis la piste", "settings_sound", "400,134>300,134+200", dict(vmax=22)),
    ("curseur : butées", "settings_sound", "690,134>790,134+200;748,134>100,134+200", dict(vmax=10)),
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
    # Allumage depuis la veille : le poste est en marche tout de suite (mode 0), mais l'écran reste sur l'heure le
    # temps que l'éclairage descende au noir ; la vue de la radio ne vient qu'ensuite
    ("veille : « Radio », l'heure reste pendant la descente", "standby", "400,200>600,250;92,432", dict(ecran=STANDBY, mode=0),
     dict(SIM_APRES="250")),
    ("veille : « Radio », puis la vue de la radio", "standby", "400,200>600,250;92,432", dict(ecran=RADIO, mode=0), REPOS),
    # Écran laissé tranquille deux secondes : il ne doit pas se redessiner (sur la carte, chaque redessin
    # envoie une image entière à la dalle). Avant la radio 0.10.0, 38 redessins dans la plupart de ces cas.
    ("repos : radio en direct, titre coupé par « … »", "radio", "", dict(redessins=range(0, 4)), REPOS),
    ("repos : après un tour de molette", "radio", "620,36>680,36+1200", dict(volume=50, redessins=range(0, 5)), REPOS),
    ("repos : enceinte Bluetooth reliée", "radio", "", dict(redessins=range(0, 4)), dict(REPOS, SIM_BT="speaker")),
    ("repos : téléphone qui joue", "radio", "", dict(redessins=range(0, 4)), dict(REPOS, SIM_BT="phone")),
    ("repos : nouvelle version annoncée", "radio", "", dict(redessins=range(0, 4)), dict(REPOS, SIM_GITHUB="nouvelle")),
    ("repos : replay en écoute", "radio", "", dict(redessins=range(0, 6)), dict(REPOS, SIM_REPLAY="play")),
    ("repos : minuteur en marche", "radio", "", dict(redessins=range(0, 5)), dict(REPOS, SIM_TIMER="600")),
    ("repos : horloge de veille", "standby", "", dict(redessins=range(0, 3)), REPOS),
    ("repos : veille, minuteur en marche", "standby", "", dict(redessins=range(0, 5)), dict(REPOS, SIM_TIMER="600")),
]


def run(sim, case):
    name, screen, path, want, *more = case
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, SIM_DEBUG="1", SIM_SID="F201", SIM_LIVE="1", SIM_TAP=path, RADIO_SIM_DIR=d, **(more[0] if more else {}))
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
