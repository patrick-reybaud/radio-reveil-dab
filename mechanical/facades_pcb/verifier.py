#!/usr/bin/env python3
"""Contrôle indépendant des fichiers de fabrication : contour et perçages relus dans les Gerber et
comparés à la géométrie des panneaux du modèle FreeCAD (variante_compacte/radio_reveil_compact.FCStd).

Le générateur facades_pcb.py part des paramètres ; ce contrôle part des solides de la CAO et des
fichiers que JLCPCB recevra. Les deux chemins ne partagent que le modèle.

    /Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/facades_pcb/verifier.py
"""
import math
import os
import re
import sys

sys.path.append('/Applications/FreeCAD.app/Contents/Resources/lib')
import FreeCAD as App
import Part
from shapely.geometry import LineString, Point, Polygon
from shapely.ops import polygonize, unary_union

HERE = os.path.dirname(os.path.abspath(__file__))
FCSTD = os.path.join(os.path.dirname(HERE), "variante_compacte", "radio_reveil_compact.FCStd")
OX, OY = 30.0, 30.0            # position du panneau sur la feuille KiCad, comme dans facades_pcb.py
DRILL_MAX = 6.3                # au-delà, JLCPCB fraise : ces trous sont dans le contour, pas dans le fichier de perçage


def gerber_outline(path):
    """Segments du fichier de contour (droites et arcs), en mm."""
    lines, cur, mode = [], None, 1
    for raw in open(path).read().replace("\n", "").split("*"):
        cmd = raw.strip()
        if cmd in ("G01", "G02", "G03"):
            mode = int(cmd[1:])
            continue
        m = re.fullmatch(r"(?:X(-?\d+))?(?:Y(-?\d+))?(?:I(-?\d+))?(?:J(-?\d+))?D0([123])", cmd)
        if not m:
            continue
        x = int(m.group(1)) / 1e6 if m.group(1) else cur[0]
        y = int(m.group(2)) / 1e6 if m.group(2) else cur[1]
        if m.group(5) == "2":
            cur = (x, y)
            continue
        if mode == 1:
            lines.append(LineString([cur, (x, y)]))
        else:
            cx, cy = cur[0] + int(m.group(3) or 0) / 1e6, cur[1] + int(m.group(4) or 0) / 1e6
            r = math.hypot(cur[0] - cx, cur[1] - cy)
            a0, a1 = math.atan2(cur[1] - cy, cur[0] - cx), math.atan2(y - cy, x - cx)
            if mode == 2:          # sens horaire
                while a1 >= a0 - 1e-12:
                    a1 -= 2 * math.pi
            else:
                while a1 <= a0 + 1e-12:
                    a1 += 2 * math.pi
            n = max(8, int(abs(a1 - a0) * r / 0.02))
            pts = [(cx + r * math.cos(a0 + (a1 - a0) * i / n), cy + r * math.sin(a0 + (a1 - a0) * i / n)) for i in range(n + 1)]
            pts[0], pts[-1] = cur, (x, y)          # extrémités exactes du fichier : les arcs se raccordent aux droites
            lines.append(LineString(pts))
        cur = (x, y)
    return lines


def excellon(path):
    tools, hits, tool = {}, [], None
    for line in open(path):
        line = line.strip()
        m = re.fullmatch(r"T(\d+)C([\d.]+)", line)
        if m:
            tools[m.group(1)] = float(m.group(2))
            continue
        m = re.fullmatch(r"T(\d+)", line)
        if m:
            tool = m.group(1)
            continue
        m = re.fullmatch(r"X(-?[\d.]+)Y(-?[\d.]+)", line)
        if m:
            hits.append((float(m.group(1)), float(m.group(2)), tools[tool]))
    return hits


def cad_panel(doc, body_name, plane_name):
    """Contour extérieur, cercles et autres découpes de la face du panneau, en (X, Z) du boîtier."""
    body, pl = doc.getObject(body_name), doc.getObject(plane_name)
    G = pl.getGlobalPlacement()
    inv, n = G.inverse(), G.Rotation.multVec(App.Vector(0, 0, 1))
    faces = [f for f in body.Shape.Faces if f.Surface.isPlanar() and abs(f.normalAt(0, 0).dot(n)) > 0.999]
    top = max(faces, key=lambda f: f.CenterOfMass.dot(n))
    circles, polys = [], []
    for w in top.Wires:
        es = w.Edges
        if all(isinstance(e.Curve, Part.Circle) for e in es) and abs(w.Length - 2 * math.pi * es[0].Curve.Radius) < 1e-3:
            c = inv.multVec(es[0].Curve.Center)
            circles.append((c.x, c.y, 2 * es[0].Curve.Radius))
        else:
            pts = [inv.multVec(q) for q in w.discretize(Deflection=0.002)]
            polys.append(Polygon([(q.x, q.y) for q in pts]).buffer(0))
    outer = max(polys, key=lambda g: g.area)
    return outer, circles, [g for g in polys if g is not outer], body.Shape.BoundBox.YLength


def check(name, cad, mirror):
    outer, circles, cutouts, thickness = cad
    x0, z0, x1, z1 = outer.bounds
    W, H = x1 - x0, z1 - z0
    to_av = (lambda x, z: (x1 - x, z - z0)) if mirror else (lambda x, z: (x - x0, z - z0))
    base = os.path.join(HERE, "jlcpcb", name, name)
    faces = sorted(polygonize(unary_union(gerber_outline(base + "-Edge_Cuts.gm1"))), key=lambda g: -g.area)
    g_av = lambda g: Polygon([(x - OX, y + OY + H) for x, y in g.exterior.coords])
    board, g_cut = g_av(faces[0]), [g_av(g) for g in faces[1:]]
    hits = [(x - OX, y + OY + H, d) for x, y, d in excellon(base + "-NPTH.drl")]
    out, ok = [], True

    def line(label, good, detail=""):
        nonlocal ok
        ok = ok and good
        out.append("  %s %s%s" % ("OK  " if good else "ECART", label, (" : " + detail) if detail else ""))

    bx0, by0, bx1, by1 = board.bounds
    line("contour %.2f x %.2f mm, épaisseur du panneau dans la CAO %.1f mm" % (W, H, thickness),
         max(abs(bx0), abs(by0), abs(bx1 - W), abs(by1 - H)) < 0.005, "Gerber %.3f x %.3f" % (bx1 - bx0, by1 - by0))
    drilled = [(to_av(x, z), d) for x, z, d in circles if d <= DRILL_MAX]
    milled = [Point(to_av(x, z)).buffer(d / 2, quad_segs=256) for x, z, d in circles if d > DRILL_MAX]
    worst, missing = 0.0, []
    for (a, v), d in drilled:
        near = [math.hypot(a - ha, v - hv) for ha, hv, hd in hits if abs(hd - d) < 0.001]
        if not near or min(near) > 0.005:
            missing.append("Ø%g en %.2f / %.2f" % (d, a, v))
        else:
            worst = max(worst, min(near))
    line("%d perçages de la CAO retrouvés dans le fichier de perçage (%d coups)" % (len(drilled), len(hits)),
         not missing and len(hits) == len(drilled), ", ".join(missing) or "écart maxi %.4f mm" % worst)
    wanted = milled + [Polygon([to_av(x, z) for x, z in g.exterior.coords]).buffer(0) for g in cutouts]
    line("%d découpes dans le contour pour %d dans la CAO" % (len(g_cut), len(wanted)), len(g_cut) == len(wanted))
    for w in wanted:
        match = min(g_cut, key=lambda g: g.centroid.distance(w.centroid))
        diff = match.symmetric_difference(w).area
        bx = w.bounds
        # Les coins vifs d'une découpe rectangulaire sortent au rayon de la fraise : 0,5 mm dessiné, soit 0,21 mm² d'écart.
        sharp = abs(w.area - (bx[2] - bx[0]) * (bx[3] - bx[1])) < 0.01
        # Les deux tracés sont des polygones inscrits (flèche de 0,002 mm) : tolérance proportionnelle au périmètre.
        # Un décalage de 0,01 mm d'une découpe donnerait un écart de l'ordre de son périmètre x 0,01 mm.
        tol = 0.02 + 0.002 * w.length + (0.22 if sharp else 0.0)
        line("découpe %.2f x %.2f mm centrée en %.2f / %.2f" % (bx[2] - bx[0], bx[3] - bx[1], w.centroid.x, w.centroid.y),
             diff < tol and match.centroid.distance(w.centroid) < 0.01, "écart de surface %.3f mm²%s" % (diff, " (coins au rayon de fraise)" if sharp else ""))
    print("%s : %s" % (name, "conforme à la CAO" if ok else "ÉCARTS"), flush=True)
    print("\n".join(out), flush=True)
    return ok


def main():
    doc = App.openDocument(FCSTD)
    ok = check("tuner1975_front_panel", cad_panel(doc, "Facade", "Plan_facade"), False)
    ok = check("tuner1975_back_panel", cad_panel(doc, "Dos", "Plan_dos"), True) and ok
    sys.stdout.flush()
    os._exit(0 if ok else 1)


if __name__ == "__main__":
    main()
