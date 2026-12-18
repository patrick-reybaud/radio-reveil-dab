# -*- coding: utf-8 -*-
"""
Export des pièces visibles du « Tuner 1975 » (version basse) pour le rendu réaliste de Blender
(rendu_interieur.py). Lit radio_reveil_compact.FCStd, maille chaque pièce en repère global, en mètres,
avec des normales lissées face par face (arêtes vives entre faces), et écrit :
  - pieces.npz : pour chaque pièce i, v<i> (sommets), n<i> (normales), t<i> (triangles) ;
  - pieces.json : nom, matériau et boîte englobante de chaque pièce, plus quelques repères (verre de l'écran).

Lancement, depuis la racine du dépôt :
  LANG=fr_FR.UTF-8 /Applications/FreeCAD.app/Contents/Resources/bin/python \
      mechanical/variante_compacte/export_rendu.py <dossier de sortie>
"""
import json
import os
import tempfile
import sys

sys.path.append("/Applications/FreeCAD.app/Contents/Resources/lib")
import FreeCAD as App  # noqa: E402
import numpy as np  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
FCSTD = os.path.join(HERE, "radio_reveil_compact.FCStd")

# Pièces internes invisibles de l'extérieur : non exportées (le modèle de la carte et ses entretoises pèsent lourd).
SKIP_GROUPS = {"Cablage", "Shield", "Cales_ecran", "IRM_30_12ST", "DCDC_12_5V", "ESP32_Audio_Kit", "Ampli_TPA3118",
               "Entretoises_ampli", "DAB_PCB_nu"}
SKIP_LABELS = ("MB1248", "Entretoise 94868A604")


def material(name, label, group):
    """Matériau de rendu d'une pièce, d'après son nom et son conteneur."""
    if name in ("Dessus", "Dessous", "Cote_G", "Cote_D"):
        return "teck_" + name.lower()
    if name.endswith("_FR4"):
        return "fr4"
    if name.endswith("_cuivre_ENIG"):
        return "enig"
    if name.endswith("_serigraphie"):
        return "serigraphie"
    if name.endswith("_vernis_noir"):
        return "vernis_noir"
    if label.startswith("MB1166"):
        return "ecran"
    if name in ("HP_membrane", "HP_cache_noyau"):
        return "membrane"
    if group == "HP":
        return "hp_noir"
    if group == "Grille_HP":
        return "grille"
    if name == "Capuchon_B1":
        return "capuchon"
    if name.startswith("Pied"):
        return "caoutchouc"
    if name.startswith("Vis_pied"):
        return "inox"
    if group == "Antenne_telescopique":
        return "chrome"
    if group in ("SMA_antenne",) or name == "Cable_ecrou_SMA":
        return "laiton"
    if name.startswith(("Vis_", "Ecrou_", "Rondelle_")):
        return "vis_noires"
    return "plastique_noir"


def mesh(shape, tol):
    """Triangles orientés vers l'extérieur et normales lissées dans chaque face (pas entre les faces)."""
    vs, ns, ts = [], [], []
    base = 0
    for f in shape.Faces:
        pts, tris = f.tessellate(tol)
        if not tris:
            continue
        p = np.array([(q.x, q.y, q.z) for q in pts], dtype=np.float64)
        t = np.array(tris, dtype=np.int64)
        tn = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])   # normale x 2 x aire
        # Sens de la face : comparé à la normale de la surface au centre de chaque triangle.
        c = p[t].mean(axis=1)
        ref = []
        for q in c[:: max(1, len(c) // 8)]:
            try:
                u, v = f.Surface.parameter(App.Vector(*q))
                n = f.normalAt(u, v)
                ref.append((n.x, n.y, n.z))
            except Exception:
                pass
        if ref:
            sample = tn[:: max(1, len(c) // 8)][: len(ref)]
            if (sample * np.array(ref)).sum() < 0:
                t = t[:, ::-1]
                tn = -tn
        vn = np.zeros_like(p)
        for k in range(3):
            np.add.at(vn, t[:, k], tn)
        ln = np.linalg.norm(vn, axis=1)
        ln[ln == 0] = 1
        vs.append(p)
        ns.append(vn / ln[:, None])
        ts.append(t + base)
        base += len(p)
    if not vs:
        return None
    return np.vstack(vs) / 1000.0, np.vstack(ns), np.vstack(ts)


def main(out):
    os.makedirs(out, exist_ok=True)
    doc = App.openDocument(FCSTD)
    parts, arrays = [], {}

    def add(o, group):
        if not hasattr(o, "Shape") or o.Shape.isNull():
            return
        try:
            if o.Shape.Volume <= 0 and not o.Shape.Faces:
                return
        except Exception:
            return
        if o.Label.startswith(SKIP_LABELS):
            return
        s = o.Shape.copy()
        s.Placement = o.getGlobalPlacement()
        mat = material(o.Name, o.Label, group)
        tol = 0.02 if mat in ("chrome", "laiton", "vis_noires", "inox", "capuchon", "caoutchouc") else 0.05
        m = mesh(s, tol)
        if m is None:
            return
        i = len(parts)
        arrays["v%d" % i], arrays["n%d" % i], arrays["t%d" % i] = m[0].astype(np.float32), m[1].astype(np.float32), m[2].astype(np.int32)
        b = s.BoundBox
        parts.append({"nom": o.Name, "label": o.Label, "materiau": mat, "groupe": group,
                      "boite_m": [b.XMin / 1000, b.YMin / 1000, b.ZMin / 1000, b.XMax / 1000, b.YMax / 1000, b.ZMax / 1000]})

    def walk(o, group):
        if o.TypeId in ("App::Part", "App::DocumentObjectGroup"):
            if o.Name in SKIP_GROUPS:
                return
            g = group if o.Name in ("Composants", "Repere_facade", "Repere_dos", "Disco", "Disco_carte", "STM32H747I_DISCO") else o.Name
            for c in o.Group:
                walk(c, g)
        else:
            add(o, group)

    for name in ("Dessus", "Dessous", "Cote_G", "Cote_D"):
        add(doc.getObject(name), "Bois")
    for name in ("Facade_JLCPCB", "Dos_JLCPCB", "Composants"):
        walk(doc.getObject(name), None)

    # Repères : verre de l'écran (face avant du module MB1166) et fenêtre de la façade.
    lcd = next(p for p in parts if p["label"].startswith("MB1166"))
    info = {"pieces": parts, "ecran_verre_m": lcd["boite_m"],
            "source": os.path.relpath(FCSTD, os.path.dirname(HERE)), "unite": "m, repère FreeCAD (X droite, Y vers l'arrière, Z haut)"}
    np.savez_compressed(os.path.join(out, "pieces.npz"), **arrays)
    with open(os.path.join(out, "pieces.json"), "w", encoding="utf-8") as fh:
        json.dump(info, fh, ensure_ascii=False, indent=1)
    tri = sum(len(arrays["t%d" % i]) for i in range(len(parts)))
    print("%d pièces, %d triangles -> %s" % (len(parts), tri, out), flush=True)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(tempfile.gettempdir(), "tuner1975_rendu_export"))   # hors du dépôt : maillages lourds
