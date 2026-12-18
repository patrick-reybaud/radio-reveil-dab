#!/usr/bin/env python3
"""Fichiers de fabrication et d'assemblage pour JLCPCB : fab_jlcpcb.py <dossier du projet>

Écrit dans <projet>/fab/jlcpcb/ :
  - shield_discovery_gerber.zip : Gerber et perçages, à déposer tel quel ;
  - bom_jlcpcb.csv : nomenclature des composants montés en surface, au format de JLCPCB ;
  - cpl_jlcpcb.csv : position et rotation de ces composants (face du dessus).
Les connecteurs, les barrettes et les points de test, traversants, ne sont pas dans ces deux fichiers :
ils se soudent à la main.

Les rotations sont celles de KiCad, corrigées des écarts habituels entre ses empreintes et les bobines
de JLCPCB (ROT). À contrôler dans l'aperçu de placement de JLCPCB avant de valider une commande.
"""
import csv, os, re, shutil, subprocess, sys, zipfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netlist

CLI = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"
NAME = "shield_discovery"
LAYERS = "F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts"
# écart de rotation entre l'empreinte KiCad et le composant en bobine chez JLCPCB, en degrés. Contrôlé le
# 8 décembre 2026 dans l'aperçu de placement de JLCPCB, avec les références de LCSC ci-dessous : U1, Q1, Q2,
# diodes et LED tombent juste. Les condensateurs électrolytiques (CP_Elec) n'ont pas besoin de correction :
# avec les 180° qu'on leur donne d'habitude, l'aperçu les montrait à l'envers.
ROT = [(r"^SOT-223", 180), (r"^SOT-23", 180), (r"^SOIC-8", 270)]
# désignation envoyée à JLCPCB pour chaque valeur du schéma. En ASCII : JLCPCB lit mal le « Ω » et le « µ ».
COMMENT = {
    "100": "100R 1% 0805", "470": "470R 1% 0805", "1k": "1k 1% 0805", "100k": "100k 1% 0805", "220k": "220k 1% 0805",
    "2.2k": "2.2k 1% 1206", "100nF 50V": "100nF 50V X7R 0805", "2.2µF 25V": "2.2uF 50V X5R 0805", "10µF 25V": "10uF 25V X5R 0805",
    "22µF 10V": "22uF 25V X5R 1206", "100µF 25V": "100uF 25V SMD D6.3xL7.7mm", "220µF 16V": "220uF 16V SMD D6.3xL7.7mm",
    "LED rouge": "LED red 0805",
}
# numéro de catalogue JLCPCB/LCSC de chaque valeur, relevé le 8 décembre 2026 : stock et classe (Basic, sans
# frais ; Extended, 3 $ par référence) changent, à revoir avant une nouvelle commande.
LCSC = {
    "100": "C17408", "470": "C17710", "1k": "C17513", "100k": "C149504", "220k": "C17556",   # Basic
    "2.2k": "C17948",                                                                         # Extended
    "100nF 50V": "C49678", "2.2µF 25V": "C377773", "10µF 25V": "C15850", "22µF 10V": "C12891",  # Basic
    "100µF 25V": "C970685", "220µF 16V": "C970695",                                           # Extended, 105 °C
    "LED rouge": "C84256", "SS14": "C2480", "2N7002": "C8545",                                # Basic
    "SMBJ15A": "C2760888", "SMBJ5.0A": "C19077558", "AO4407A": "C16072", "LDL1117S33R": "C435835",  # Extended
}


def key(ref):
    m = re.match(r"([A-Z]+)(\d+)", ref)
    return (m.group(1), int(m.group(2)))


def main(d):
    out = os.path.join(d, "fab", "jlcpcb")
    gdir = os.path.join(out, "gerber")
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(gdir)
    pcb = os.path.join(d, NAME + ".kicad_pcb")
    run = lambda *a: subprocess.run([CLI] + list(a), check=True, capture_output=True)
    run("pcb", "export", "gerbers", "-o", gdir + "/", "-l", LAYERS, "--subtract-soldermask", pcb)
    run("pcb", "export", "drill", "-o", gdir + "/", "--format", "excellon", "--excellon-units", "mm",
        "--excellon-zeros-format", "decimal", "--excellon-separate-th", pcb)
    files = sorted(f for f in os.listdir(gdir) if not f.endswith(".gbrjob"))
    with zipfile.ZipFile(os.path.join(out, NAME + "_gerber.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        for f in files:
            z.write(os.path.join(gdir, f), f)
    # positions : composants CMS du dessus
    pos = os.path.join(out, "pos.csv")
    run("pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "front", "--smd-only", "--exclude-dnp", "-o", pos, pcb)
    rows = list(csv.DictReader(open(pos, encoding="utf-8")))
    os.remove(pos)
    placed = {}
    with open(os.path.join(out, "cpl_jlcpcb.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in sorted(rows, key=lambda r: key(r["Ref"])):
            rot = float(r["Rot"]) % 360
            for pat, dr in ROT:
                if re.match(pat, r["Package"]):
                    rot = (rot + dr) % 360
            w.writerow([r["Ref"], "%.4fmm" % float(r["PosX"]), "%.4fmm" % float(r["PosY"]), "Top", "%g" % rot])
            placed[r["Ref"]] = r["Package"]
    # nomenclature
    nets, comps = netlist.read(os.path.join(d, "build", NAME + ".net"))
    groups = {}
    for ref in placed:
        c = comps[ref]
        groups.setdefault((c["value"], c["footprint"].split(":")[-1]), []).append(ref)
    with open(os.path.join(out, "bom_jlcpcb.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (value, fp), refs in sorted(groups.items(), key=lambda kv: key(sorted(kv[1], key=key)[0])):
            refs.sort(key=key)
            w.writerow([COMMENT.get(value, value), ",".join(refs), fp, LCSC.get(value, "")])
    hand = sorted((r for r in comps if r not in placed), key=key)
    print("écrit :", out)
    print("  Gerber :", ", ".join(files))
    print("  assemblage : %d composants CMS en %d lignes ; à souder à la main : %s" % (len(placed), len(groups), " ".join(hand)))


if __name__ == "__main__":
    main(sys.argv[1])
