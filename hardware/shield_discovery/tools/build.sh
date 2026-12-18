#!/bin/bash
# Régénère tout le projet KiCad du shield à partir des scripts : schéma, contrôles, circuit imprimé,
# routage, nomenclature et documents. Écrase shield_discovery.kicad_sch, .kicad_pcb et .kicad_pro :
# une retouche faite à la main dans KiCad est perdue si on relance ce script.
set -e -o pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJ="$(dirname "$HERE")"
KICAD=/Applications/KiCad/KiCad.app/Contents
CLI="$KICAD/MacOS/kicad-cli"
KPY="$KICAD/Frameworks/Python.framework/Versions/3.9/bin/python3"
quiet() { grep -v -e Fontconfig -e 'assert ""traits""' || true; }
mkdir -p "$PROJ/build" "$PROJ/doc"

echo "== schéma"
python3 "$HERE/gen_sch.py" "$PROJ" "${1:-$(date +%Y-%m-%d)}"
python3 "$HERE/verify_sch.py" "$PROJ" 2>&1 | quiet
echo "== circuit imprimé"
"$KPY" "$HERE/gen_pcb.py" "$PROJ" 2>&1 | quiet
"$KPY" "$HERE/route_pcb.py" "$PROJ" 2>&1 | quiet
python3 "$HERE/check_pcb.py" "$PROJ" --unconnected --parity 2>&1 | quiet
echo "== documents"
python3 "$HERE/bom.py" "$PROJ"
python3 "$HERE/fab_jlcpcb.py" "$PROJ" 2>&1 | quiet
"$CLI" sch export pdf -o "$PROJ/doc/schema.pdf" "$PROJ/shield_discovery.kicad_sch" >/dev/null 2>&1
# gabarit de vérification : contour du shield, connecteurs et repères de la Discovery (couche Cmts.User), à l'échelle 1
"$CLI" pcb export pdf -o "$PROJ/doc/gabarit_echelle_1.pdf" --layers "Edge.Cuts,Cmts.User" --mode-single --black-and-white --drill-shape-opt 0 --scale 1 "$PROJ/shield_discovery.kicad_pcb" >/dev/null 2>&1
"$CLI" pcb render --side top --rotate "-55,0,-25" --perspective --zoom 0.9 --width 1500 --height 1100 --background opaque -o "$PROJ/doc/shield_3d.png" "$PROJ/shield_discovery.kicad_pcb" >/dev/null 2>&1
"$CLI" pcb render --side top --width 1400 --height 1200 --background opaque -o "$PROJ/doc/shield_dessus.png" "$PROJ/shield_discovery.kicad_pcb" >/dev/null 2>&1
"$CLI" pcb render --side bottom --width 1400 --height 1200 --background opaque -o "$PROJ/doc/shield_dessous.png" "$PROJ/shield_discovery.kicad_pcb" >/dev/null 2>&1
ls "$PROJ/doc"
