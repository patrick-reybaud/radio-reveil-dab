#!/usr/bin/env python3
"""Nomenclature du shield, d'après la netlist du schéma : bom.py <dossier du projet> → doc/nomenclature.csv"""
import csv, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netlist

# remarque par repère ; une même remarque n'est écrite qu'une fois par ligne
NOTES = {
    "Q1": "MOSFET canal P, -30 V, SO-8, brochage S S S G D D D D, RDS(on) de 40 mΩ au plus à VGS = -4,5 V, VGS admissible d'au moins ±20 V (AO4407A, SI4435DDY, FDS4435BZ, IRF7416)",
    "U1": "Régulateur 3,3 V 1 A, SOT-223, brochage 1 = masse, 2 = sortie (languette), 3 = entrée, chute de 0,5 V au plus (LDL1117S33R, AP2114H-3.3). Pas d'AP7361C (autre brochage) ni d'AMS1117 (chute trop forte)",
    "D1": "Diode d'écrêtage unidirectionnelle, boîtier SMB", "D2": "Diode d'écrêtage unidirectionnelle, boîtier SMB",
    "D3": "Schottky 1 A 40 V, boîtier SMA",
    "C1": "Électrolytique aluminium CMS, 6,3 x 7,7 mm", "C7": "Électrolytique aluminium CMS, 6,3 x 7,7 mm",
    "C4": "Électrolytique aluminium CMS, 6,3 x 7,7 mm",
    "C2": "Céramique X7R", "C3": "Céramique X7R", "C5": "Céramique X5R ou X7R", "C6": "Céramique X5R ou X7R",
    "J1": "Bornier à vis 2 points, pas 5,08 mm, fils jusqu'à 1,5 mm² ou AWG 16 (type KF301 ou MKDS 1,5)",
    "J2": "Bornier à vis 2 points, pas 5,08 mm, fils jusqu'à 1,5 mm² ou AWG 16 (type KF301 ou MKDS 1,5)",
    "J3": "Bornier à vis 2 points, pas 5,08 mm, fils jusqu'à 1,5 mm² ou AWG 16 (type KF301 ou MKDS 1,5)",
    "J4": "Bornier à vis 2 points, pas 5,08 mm, fils jusqu'à 1,5 mm² ou AWG 16 (type KF301 ou MKDS 1,5)",
    "J5": "Embase HE10 2x7 droite, pas 2,54 mm, avec détrompeur. Prévoir aussi la nappe 14 fils et ses deux fiches HE10 femelles",
    "J6": "Barrette mâle droite, pas 2,54 mm, soudée SOUS la carte", "J7": "Barrette mâle droite, pas 2,54 mm, soudée SOUS la carte",
    "J8": "Barrette mâle droite, pas 2,54 mm, soudée SOUS la carte",
    "J9": "Barrette mâle droite, pas 2,54 mm, soudée SOUS la carte (maintien mécanique seulement)",
    "R16": "R16, R17 et R18 : liaison série de secours, facultatives", "R17": "R16, R17 et R18 : liaison série de secours, facultatives",
    "R18": "R16, R17 et R18 : liaison série de secours, facultatives",
    "LED1": "LED 0805, couleur au choix",
    "TP1": "Pastille de test, rien à monter", "TP2": "Pastille de test, rien à monter", "TP3": "Pastille de test, rien à monter",
    "TP4": "Pastille de test, rien à monter", "TP5": "Pastille de test, rien à monter",
}


def key(ref):
    m = re.match(r"([A-Z]+)(\d+)", ref)
    return (m.group(1), int(m.group(2)))


def main(d):
    nets, comps = netlist.read(os.path.join(d, "build", "shield_discovery.net"))
    groups = {}
    for ref, c in comps.items():
        groups.setdefault((c["value"], c["footprint"]), []).append(ref)
    rows = []
    for (value, fp), refs in groups.items():
        refs.sort(key=key)
        note = " ; ".join(dict.fromkeys(NOTES[r] for r in refs if r in NOTES))
        rows.append((key(refs[0]), [" ".join(refs), len(refs), value, fp.split(":")[-1], note]))
    rows.sort()
    os.makedirs(os.path.join(d, "doc"), exist_ok=True)
    out = os.path.join(d, "doc", "nomenclature.csv")
    with open(out, "w", newline="", encoding="utf-8-sig") as f:      # avec marque d'ordre : lisible tel quel dans un tableur
        w = csv.writer(f, delimiter=";")
        w.writerow(["Repères", "Quantité", "Valeur", "Empreinte", "Remarque"])
        for _, r in rows:
            w.writerow(r)
    print("écrit :", out, "|", len(rows), "lignes,", len(comps), "composants")


if __name__ == "__main__":
    main(sys.argv[1])
