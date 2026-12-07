#!/usr/bin/env python3
"""Façade et dos du radio-réveil Tuner 1975 en circuit imprimé, pour JLCPCB.

Version basse (129 mm) : deux panneaux de 237,5 x 117 mm en FR4 de 1,6 mm, vernis noir, sérigraphie
blanche. Façade « sillons et cadran » d'après mechanical/maquettes/maquette_facade_pcb.py, finition
ENIG ; dos sobre, sans cuivre. Tous les textes des panneaux sont en anglais.

Les cotes viennent de la CAO : variante_compacte/controle_mecanique.json (paramètres) et
validation.json (perçages, recoupés ici un par un). Le script écrit, dans ce dossier :
  - tuner1975_front_panel.kicad_pcb et tuner1975_back_panel.kicad_pcb (KiCad, modifiables) ;
  - jlcpcb/tuner1975_front_panel.zip et jlcpcb/tuner1975_back_panel.zip (Gerber + perçages) ;
  - apercu_*.png (rendus KiCad des deux faces de chaque panneau).

Lancement, avec le Python de FreeCAD (fontTools, shapely) et kicad-cli dans le PATH :
    /Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/facades_pcb/facades_pcb.py

Repère des panneaux : (a, v) en mm, a vers la droite et v vers le haut, vu du côté « dessus » du
circuit (la face visible : avant de la façade, extérieur du dos). Origine au coin bas gauche.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import uuid
import zipfile

from fontTools.pens.basePen import BasePen
from fontTools.ttLib import TTFont
from shapely import affinity
from shapely.geometry import LineString, MultiPolygon, Point, Polygon, box
from shapely.ops import unary_union

HERE = os.path.dirname(os.path.abspath(__file__))
MECA = os.path.dirname(HERE)
SRC = os.path.join(MECA, "variante_compacte")
LOGO_TOOLS = os.path.expanduser("~/Documents/Workspaces/Workspace_Multiplex/tools")      # logo_electrocrea.py de l'utilisateur
LOGO_CACHE = os.path.join(HERE, "logo_electrocrea_polygones.json")

VERSION = "V1.0"
DATE = "2026-12"
MODEL = "TUNER 1975"
RATING = "100-240 V ~ 50/60 Hz  ·  35 W MAX"       # entrée de l'alimentation IRM-30-12ST ; 30 W de sortie, rendement 86 %
FUSE = "T1A L 250 V"                               # 5 x 20 mm temporisé, valeur du projet, à confirmer avant commande

OX, OY = 30.0, 30.0            # position du panneau sur la feuille KiCad
CU_EDGE = 0.6                  # cuivre à cette distance des bords et des découpes
CU_HOLE = 0.5                  # cuivre à cette distance des perçages
FUTURA = "/System/Library/Fonts/Supplemental/Futura.ttc"
HELV = "/System/Library/Fonts/HelveticaNeue.ttc"
FONTS = {"futura": (FUTURA, 0), "futura-bold": (FUTURA, 2), "helv": (HELV, 10)}

# Canaux DAB de la bande III : blocs 5A à 13F, fréquences centrales en MHz.
BLOCKS = []
for n, f in ((5, 174.928), (6, 181.936), (7, 188.928), (8, 195.936), (9, 202.928), (10, 209.936), (11, 216.928), (12, 223.936)):
    BLOCKS += [("%d%s" % (n, c), f + 1.712 * i) for i, c in enumerate("ABCD")]
BLOCKS += [("13" + c, f) for c, f in zip("ABCDEF", (230.784, 232.496, 234.208, 235.776, 237.488, 239.200))]


# ------------------------------------------------------------------------------------------ texte
class Flatten(BasePen):
    """Contours d'un glyphe en polylignes."""
    def __init__(self, glyphset, steps=10):
        super().__init__(glyphset)
        self.steps, self.contours, self.cur = steps, [], None

    def _moveTo(self, p):
        self.cur = [p]

    def _lineTo(self, p):
        self.cur.append(p)

    def _curveToOne(self, p1, p2, p3):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            self.cur.append(tuple((1 - t) ** 3 * a + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t * t * c + t ** 3 * d
                                  for a, b, c, d in zip(p0, p1, p2, p3)))

    def _qCurveToOne(self, p1, p2):
        p0 = self.cur[-1]
        for i in range(1, self.steps + 1):
            t = i / self.steps
            self.cur.append(tuple((1 - t) ** 2 * a + 2 * (1 - t) * t * b + t * t * c for a, b, c in zip(p0, p1, p2)))

    def _closePath(self):
        if self.cur and len(self.cur) > 2:
            self.contours.append(self.cur)
        self.cur = None

    _endPath = _closePath


_fonts = {}


def font(key):
    if key not in _fonts:
        path, index = FONTS[key]
        f = TTFont(path, fontNumber=index)
        _fonts[key] = (f, f.getGlyphSet(), f.getBestCmap(), f["head"].unitsPerEm)
    return _fonts[key]


def text(s, key, size, a, v, anchor="start", tracking=0.0):
    """Texte en polygones. size : corps (cadratin) en mm ; (a, v) : point d'ancrage sur la ligne de base."""
    f, gs, cmap, upm = font(key)
    k = size / upm
    parts, x = [], 0.0
    for ch in s:
        name = cmap.get(ord(ch))
        if name is None:
            raise KeyError("Caractère %r absent de la police %s" % (ch, key))
        pen = Flatten(gs)
        gs[name].draw(pen)
        geom = None
        for c in sorted(pen.contours, key=lambda c: -abs(Polygon(c).area)):      # les évidements par différence symétrique
            poly = Polygon(c).buffer(0)
            geom = poly if geom is None else geom.symmetric_difference(poly)
        if geom is not None and not geom.is_empty:
            parts.append(affinity.translate(affinity.scale(geom, k, k, origin=(0, 0)), x, 0))
        x += f["hmtx"][name][0] * k + tracking
    width = x - tracking
    dx = {"start": 0.0, "middle": -width / 2, "end": -width}[anchor]
    return affinity.translate(unary_union(parts), a + dx, v)


# ---------------------------------------------------------------------------------------- KiCad
class Board:
    def __init__(self, name, title, W, H, finish):
        self.name, self.title, self.W, self.H, self.finish = name, title, W, H, finish
        self.items, self.holes = [], []

    def xy(self, a, v):
        return "%.4f %.4f" % (OX + a, OY + self.H - v)

    def _uid(self):
        return str(uuid.uuid4())

    def line(self, layer, p, q, w):
        self.items.append('(gr_line (start %s) (end %s) (stroke (width %.3f) (type solid)) (layer "%s") (uuid "%s"))'
                          % (self.xy(*p), self.xy(*q), w, layer, self._uid()))

    def arc(self, layer, s, m, e, w):
        self.items.append('(gr_arc (start %s) (mid %s) (end %s) (stroke (width %.3f) (type solid)) (layer "%s") (uuid "%s"))'
                          % (self.xy(*s), self.xy(*m), self.xy(*e), w, layer, self._uid()))

    def arc_c(self, layer, c, r, a0, a1, w):
        """Arc de centre c, du cap a0 au cap a1 (degrés, sens trigonométrique dans le repère du panneau)."""
        pt = lambda t: (c[0] + r * math.cos(math.radians(t)), c[1] + r * math.sin(math.radians(t)))
        self.arc(layer, pt(a0), pt((a0 + a1) / 2), pt(a1), w)

    def circle(self, layer, c, r, w):
        self.items.append('(gr_circle (center %s) (end %s) (stroke (width %.3f) (type solid)) (fill none) (layer "%s") (uuid "%s"))'
                          % (self.xy(*c), self.xy(c[0] + r, c[1]), w, layer, self._uid()))

    def poly(self, layer, pts):
        self.items.append('(gr_poly (pts %s) (stroke (width 0) (type solid)) (fill solid) (layer "%s") (uuid "%s"))'
                          % (" ".join("(xy %s)" % self.xy(*p) for p in pts), layer, self._uid()))

    def geom(self, layer, g, mirror=False):
        """Polygones shapely ; les évidements sont ouverts par des coupes verticales (KiCad ne connaît que des polygones simples)."""
        if mirror:
            g = affinity.scale(g, -1, 1, origin=(self.W / 2, 0))
        for p in simple_polygons(g):
            self.poly(layer, list(p.exterior.coords)[:-1])

    def rounded_rect(self, layer, a0, v0, a1, v1, r, w):
        self.line(layer, (a0 + r, v0), (a1 - r, v0), w)
        self.line(layer, (a0 + r, v1), (a1 - r, v1), w)
        self.line(layer, (a0, v0 + r), (a0, v1 - r), w)
        self.line(layer, (a1, v0 + r), (a1, v1 - r), w)
        for c, t in (((a0 + r, v0 + r), 180), ((a1 - r, v0 + r), 270), ((a1 - r, v1 - r), 0), ((a0 + r, v1 - r), 90)):
            self.arc_c(layer, c, r, t, t + 90, w)

    def hole(self, a, v, d):
        self.holes.append((a, v, d))

    def write(self, path):
        o = ['(kicad_pcb (version 20240108) (generator "tuner1975_facades_pcb") (generator_version "1.0")',
             '  (general (thickness 1.6) (legacy_teardrops no))', '  (paper "A3")',
             '  (title_block (title "%s") (date "%s") (rev "%s") (company "Electro-crea"))' % (self.title, DATE, VERSION),
             '  (layers (0 "F.Cu" signal) (31 "B.Cu" signal) (32 "B.Adhes" user "B.Adhesive") (33 "F.Adhes" user "F.Adhesive")',
             '    (34 "B.Paste" user) (35 "F.Paste" user) (36 "B.SilkS" user "B.Silkscreen") (37 "F.SilkS" user "F.Silkscreen")',
             '    (38 "B.Mask" user) (39 "F.Mask" user) (40 "Dwgs.User" user "User.Drawings") (41 "Cmts.User" user "User.Comments")',
             '    (42 "Eco1.User" user "User.Eco1") (43 "Eco2.User" user "User.Eco2") (44 "Edge.Cuts" user) (45 "Margin" user)',
             '    (46 "B.CrtYd" user "B.Courtyard") (47 "F.CrtYd" user "F.Courtyard") (48 "B.Fab" user) (49 "F.Fab" user))',
             '  (setup',
             '    (stackup',
             '      (layer "F.SilkS" (type "Top Silk Screen") (color "White"))',
             '      (layer "F.Paste" (type "Top Solder Paste"))',
             '      (layer "F.Mask" (type "Top Solder Mask") (color "Black") (thickness 0.01))',
             '      (layer "F.Cu" (type "copper") (thickness 0.035))',
             '      (layer "dielectric 1" (type "core") (thickness 1.51) (material "FR4") (epsilon_r 4.5) (loss_tangent 0.02))',
             '      (layer "B.Cu" (type "copper") (thickness 0.035))',
             '      (layer "B.Mask" (type "Bottom Solder Mask") (color "Black") (thickness 0.01))',
             '      (layer "B.Paste" (type "Bottom Solder Paste"))',
             '      (layer "B.SilkS" (type "Bottom Silk Screen") (color "White"))',
             '      (copper_finish "%s") (dielectric_constraints no))' % self.finish,
             '    (pad_to_mask_clearance 0) (allow_soldermask_bridges_in_footprints no))',
             '  (net 0 "")']
        for i, (a, v, d) in enumerate(self.holes, start=1):
            o.append('  (footprint "NPTH_%gmm" (layer "F.Cu") (uuid "%s") (at %s)' % (d, self._uid(), self.xy(a, v)))
            o.append('    (attr board_only exclude_from_pos_files exclude_from_bom)')
            o.append('    (property "Reference" "H%d" (at 0 -3 0) (layer "F.Fab") (hide yes) (uuid "%s") (effects (font (size 1 1) (thickness 0.15))))' % (i, self._uid()))
            o.append('    (property "Value" "NPTH %g" (at 0 3 0) (layer "F.Fab") (hide yes) (uuid "%s") (effects (font (size 1 1) (thickness 0.15))))' % (d, self._uid()))
            o.append('    (pad "" np_thru_hole circle (at 0 0) (size %g %g) (drill %g) (layers "*.Cu" "*.Mask") (uuid "%s")))' % (d, d, d, self._uid()))
        o += ["  " + s for s in self.items]
        o.append(")")
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(o) + "\n")


def simple_polygons(g):
    """Décompose une géométrie en polygones sans évidement."""
    if g.is_empty:
        return []
    if isinstance(g, Polygon):
        if not g.interiors:
            return [g] if g.area > 1e-6 else []
        x0, y0, x1, y1 = g.bounds
        cuts = sorted(Polygon(r).representative_point().x for r in g.interiors)
        xs = [x0 - 1] + cuts + [x1 + 1]
        out = []
        for a, b in zip(xs, xs[1:]):
            out += simple_polygons(g.intersection(box(a, y0 - 1, b, y1 + 1)))
        return out
    out = []
    for part in getattr(g, "geoms", []):
        out += simple_polygons(part)
    return out


def disc(c, r):
    return Point(c).buffer(r, quad_segs=48)


def rrect(a0, v0, a1, v1, r):
    return box(a0 + r, v0 + r, a1 - r, v1 - r).buffer(r, quad_segs=24)


def thin_ratio(g, width):
    """Part de la surface qui subsiste après avoir retiré tout ce qui est plus fin que width."""
    return g.buffer(-width / 2).buffer(width / 2).area / g.area


CHECKS = []


def verify(name, checks):
    for label, ok in checks:
        CHECKS.append((name, label, bool(ok)))
        if not ok:
            raise ValueError("%s : vérification manquée : %s" % (name, label))


# -------------------------------------------------------------------------------------- données
def load():
    with open(os.path.join(SRC, "controle_mecanique.json")) as f:
        p = json.load(f)["params"]
    with open(os.path.join(SRC, "validation.json")) as f:
        m = json.load(f)["mesures"]
    return p, m


def logo_polygons(h):
    """Polygones du logo Electro Créa, bloc centré en (0, 0), haut de h mm, y vers le bas."""
    try:
        sys.path.insert(0, LOGO_TOOLS)
        import logo_electrocrea as L
        polys = [[list(pt) for pt in poly] for poly in L.polygons(0.0, 0.0, 1.0)]
        with open(LOGO_CACHE, "w") as f:
            json.dump({"source": "Workspace_Multiplex/tools/logo_electrocrea.py, polygons(0, 0, 1)", "polygones": polys}, f)
    except Exception:
        with open(LOGO_CACHE) as f:
            polys = json.load(f)["polygones"]
    return [[(x * h, y * h) for x, y in poly] for poly in polys]


def check_holes(name, got, expected, tol=0.011):
    """Chaque perçage calculé ici doit exister dans validation.json, et inversement."""
    got = sorted((round(x, 3), round(z, 3)) for x, z in got)
    expected = sorted((round(x, 3), round(z, 3)) for x, z in expected)
    ok = len(got) == len(expected) and all(abs(a[0] - b[0]) < tol and abs(a[1] - b[1]) < tol for a, b in zip(got, expected))
    if not ok:
        raise ValueError("Perçages %s : %s ici, %s dans la CAO" % (name, got, expected))


# --------------------------------------------------------------------------------------- façade
def front(p, m):
    X0, Z0 = p["t_w"] - p["rb"] + p["gap"], p["gap"]
    W, H = p["larg"] - 2 * X0, p["haut"] - p["t_w"] + p["rb"] - 2 * p["gap"]
    b = Board("tuner1975_front_panel", "Tuner 1975 clock radio - front panel", W, H, "ENIG")
    P = lambda x, z: (x - X0, z - Z0)

    spk = P(p["spk_x"], p["spk_z"])
    win = (p["win_x0"] - X0, p["win_z0"] - Z0, p["win_x1"] - X0, p["win_z1"] - Z0, p["win_r"])
    btn = P(p["pb_x"], p["pb_z"])
    panel = [(x, z) for x in (p["t_w"] - p["rb"] / 2, p["larg"] / 2, p["larg"] - p["t_w"] + p["rb"] / 2)
             for z in (p["gap"] + p["rb"] / 2, p["haut"] - p["t_w"] + p["rb"] / 2)]
    screen = [(p["screw_xc"] + s * p["screw_dx"], z) for s in (-1, 1) for z in (p["vis_z1"], p["vis_z2"])]
    speaker = [(p["spk_x"] + sx * p["spk_hole_r"], p["spk_z"] + sz * p["spk_hole_r"]) for sx in (-1, 1) for sz in (-1, 1)]
    check_holes("vis de façade", panel, m["vis_panneaux_xz_mm"])
    check_holes("vis d'écran", screen, m["percages_ecran_facade_xz_mm"])
    ob = m["variante"]["bouton"]["ouverture_mm"]
    check_holes("bouton", [(p["pb_x"], p["pb_z"])], [(ob["x"], ob["z"])])
    assert abs(ob["diametre"] - p["pb_hole"]) < 1e-6 and abs(m["rayon_decoupe_ecran_mm"] - p["win_r"]) < 1e-6
    holes = [P(x, z) for x, z in panel + screen + speaker]
    for a, v in holes:
        b.hole(a, v, 3.4)

    # Contour et découpes.
    for q, r in (((0, 0), (W, 0)), ((W, 0), (W, H)), ((W, H), (0, H)), ((0, H), (0, 0))):
        b.line("Edge.Cuts", q, r, 0.1)
    b.rounded_rect("Edge.Cuts", win[0], win[1], win[2], win[3], win[4], 0.1)
    b.circle("Edge.Cuts", spk, p["grille_cut"] / 2, 0.1)
    b.circle("Edge.Cuts", btn, p["pb_hole"] / 2, 0.1)
    cutouts = unary_union([rrect(*win), disc(spk, p["grille_cut"] / 2), disc(btn, p["pb_hole"] / 2)])
    drilled = unary_union([disc(h, 1.7) for h in holes])
    inside = box(0, 0, W, H).buffer(-CU_EDGE)
    keepout = unary_union([cutouts.buffer(CU_EDGE), drilled.buffer(CU_HOLE)])

    # Cuivre du dessus : bandeau plein sous le filet, couronne du HP, sillons concentriques au-dessus.
    strip = 31.5 - Z0                                  # filet doré
    band = box(0, 0, W, strip + 0.7).intersection(inside).difference(keepout)
    b.geom("F.Cu", band)
    b.circle("F.Cu", spk, 37.0, 1.8)                   # couronne pleine de 36,1 à 37,9 mm
    half, pitch = 0.4, 1.6                             # sillons : 0,8 mm de cuivre, 0,8 mm de vide
    zone = box(0, strip + 0.7 + 0.8, W, H).intersection(box(0, 0, W, H).buffer(-(CU_EDGE + half)))
    zone = zone.difference(unary_union([cutouts.buffer(CU_EDGE + half), drilled.buffer(CU_HOLE + half)]))
    r, n_arcs = 38.6, 0
    while r < 215:
        ring = LineString([(spk[0] + r * math.cos(2 * math.pi * i / 2880), spk[1] + r * math.sin(2 * math.pi * i / 2880)) for i in range(2881)])
        cut = ring.intersection(zone)
        for seg in getattr(cut, "geoms", [cut]):
            if seg.is_empty or seg.geom_type != "LineString" or seg.length < 1.5:
                continue
            pts = list(seg.coords)
            b.arc("F.Cu", pts[0], pts[len(pts) // 2], pts[-1], 2 * half)
            n_arcs += 1
        r += pitch

    # Or (vernis ouvert sur le cuivre) : filet, couronne, cadran, pastille DAB+.
    b.line("F.Mask", (16 - X0, strip), (244.5 - X0, strip), 0.35)
    b.circle("F.Mask", spk, 37.0, 0.45)
    x0, x1, zb = 24.0 - X0, 100.0 - X0, 16.0 - Z0
    k = (x1 - x0) / (BLOCKS[-1][1] - BLOCKS[0][1])
    fx = lambda f: x0 + (f - BLOCKS[0][1]) * k
    b.line("F.Mask", (x0 - 1.2, zb), (x1 + 1.2, zb), 0.35)
    silk = []
    for name, f in BLOCKS:
        major = name.endswith("A")
        b.line("F.Mask", (fx(f), zb), (fx(f), zb + (2.9 if major else 1.6)), 0.40 if major else 0.28)
        if major:
            silk.append(text(name[:-1], "helv", 2.3, fx(f), zb + 4.0, "middle"))
    silk.append(text("BAND III  ·  174 – 240 MHz", "helv", 1.9, spk[0], zb - 3.7, "middle", 0.55))
    bz = btn[1]
    b.rounded_rect("F.Mask", 225.5 - X0, bz - 2.7, 240.0 - X0, bz + 2.7, 1.2, 0.32)
    b.geom("F.Mask", text("DAB+", "futura-bold", 3.1, 232.9 - X0, bz - 1.12, "middle", 0.35))

    # Sérigraphie blanche.
    silk.append(text("STANDBY", "helv", 2.3, btn[0] + 9.2, bz - 0.85, "start", 0.75))
    silk.append(text("CLOCK RADIO", "futura", 3.6, 222.4 - X0, bz - 1.3, "end", 1.3))
    silk = unary_union(silk)
    b.geom("F.SilkS", silk)

    # Vérifications : l'or est partout sur du cuivre, la sérigraphie est à l'écart de l'or, des trous et des têtes de vis.
    dab = text("DAB+", "futura-bold", 3.1, 232.9 - X0, bz - 1.12, "middle", 0.35)
    gold = [LineString([(16 - X0, strip), (244.5 - X0, strip)]).buffer(0.175), disc(spk, 37.225).difference(disc(spk, 36.775)),
            LineString([(x0 - 1.2, zb), (x1 + 1.2, zb)]).buffer(0.175), rrect(225.5 - X0, bz - 2.7, 240.0 - X0, bz + 2.7, 1.2).boundary.buffer(0.16), dab]
    gold += [LineString([(fx(f), zb), (fx(f), zb + (2.9 if n.endswith("A") else 1.6))]).buffer(0.2 if n.endswith("A") else 0.14) for n, f in BLOCKS]
    gold = unary_union(gold)
    copper = unary_union([band, disc(spk, 37.9).difference(disc(spk, 36.1))])
    heads = unary_union([disc(h, 2.75) for h in holes])
    verify(b.name, [
        ("or entièrement sur du cuivre plein", gold.difference(copper).area < 1e-6),
        ("or à 0,2 mm au moins du bord du cuivre", gold.difference(copper.buffer(-0.2)).area < 1e-6),
        ("or hors des têtes de vis", not gold.intersects(heads.buffer(0.3))),
        ("sérigraphie à 0,3 mm au moins de l'or", not silk.intersects(gold.buffer(0.3))),
        ("sérigraphie hors des découpes, des trous et des têtes de vis", not silk.intersects(unary_union([cutouts.buffer(0.5), heads.buffer(0.3)]))),
        ("sérigraphie dans le panneau, à 1 mm des bords", silk.within(box(1, 1, W - 1, H - 1))),
        ("traits de sérigraphie de 0,15 mm au moins", thin_ratio(silk, 0.15) > 0.97),
        ("traits d'or de 0,25 mm au moins", thin_ratio(gold, 0.25) > 0.97),
        ("cuivre à 0,6 mm des bords et des découpes, 0,5 mm des trous", not unary_union([copper, inside.difference(keepout)]).intersects(
            unary_union([cutouts.buffer(CU_EDGE - 0.01), drilled.buffer(CU_HOLE - 0.01)])) and copper.within(box(0, 0, W, H).buffer(-CU_EDGE + 0.01))),
    ])

    # Face intérieure : cuivre plein, repères hors de vue (derrière le chant de la planche du bas).
    b.geom("B.Cu", inside.difference(keepout))
    back = text("%s  ·  FRONT PANEL  ·  %s  ·  %s  ·  ELECTRO-CREA" % (MODEL, VERSION, DATE), "helv", 2.0, 177.0, 5.4, "middle", 0.3)
    b.geom("B.SilkS", back.difference(affinity.scale(keepout, -1, 1, origin=(W / 2, 0))), mirror=True)
    return b, {"sillons": n_arcs, "perçages Ø3,4": len(holes)}


# ------------------------------------------------------------------------------------------ dos
def back(p, m):
    X0, Z0 = p["t_w"] - p["rb"] + p["gap"], p["gap"]
    W, H = p["larg"] - 2 * X0, p["haut"] - p["t_w"] + p["rb"] - 2 * p["gap"]
    b = Board("tuner1975_back_panel", "Tuner 1975 clock radio - back panel", W, H, "None")
    P = lambda x, z: (X0 + W - x, z - Z0)              # dessus du circuit = face extérieure, poste vu de derrière

    panel = [(x, z) for x in (p["t_w"] - p["rb"] / 2, p["larg"] / 2, p["larg"] - p["t_w"] + p["rb"] / 2)
             for z in (p["gap"] + p["rb"] / 2, p["haut"] - p["t_w"] + p["rb"] / 2)]
    esp = [(p["esp_x"] + dx, p["esp_z"] + dz) for dx in (p["esp_hole_in"], p["esp_d"] - p["esp_hole_in"])
           for dz in (p["esp_hole_in"], p["esp_w"] - p["esp_hole_in"])]
    irm = [(p["irm_x"] + dx, p["irm_z"] + p["irm30_w"] / 2 + s * p["irm30_hole_dy"]) for dx in (p["irm30_hole_x"], p["irm30_l"] - p["irm30_hole_x"]) for s in (-1, 1)]
    dcdc = [(p["dcdc_x"] + p["dcdc_l"] / 2 + s * p["dcdc_pitch"] / 2, p["dcdc_z"] + p["dcdc_w"] / 2) for s in (-1, 1)]
    amp = [(p["amp_x"] + p["amp_w"] / 2 + sx * p["amp_pitch_x"] / 2, p["amp_z"] + p["amp_d"] / 2 + sz * p["amp_pitch_z"] / 2) for sx in (-1, 1) for sz in (-1, 1)]
    c8 = [(p["c8_x"] + s * p["c8_pitch"] / 2, p["c8_z"]) for s in (-1, 1)]
    check_holes("vis du dos", panel, m["vis_panneaux_xz_mm"])
    check_holes("ESP32", esp, m["percages_ESP32_dos_xz_mm"])
    check_holes("IRM-30", irm, m["percages_IRM_dos_xz_mm"])
    check_holes("convertisseur", dcdc, m["percages_convertisseur_dos_xz_mm"])
    check_holes("ampli", amp, m["percages_ampli_dos_xz_mm"])
    check_holes("C8", c8, m["percages_C8_dos_xz_mm"])
    ev, fu = m["event"]["percage_dos_mm"], m["decoupe_porte_fusible_mm"]
    check_holes("évent", [(p["port_x"], p["port_z"])], [(ev["x"], ev["z"])])
    check_holes("porte-fusible", [(p["fuse_x"], p["fuse_z"])], [(fu["x"], fu["z"])])
    for x, z in panel + esp + irm + dcdc + amp:
        b.hole(*P(x, z), 3.4)
    for x, z in c8:
        b.hole(*P(x, z), p["c8_fix_d"])

    for q, r in (((0, 0), (W, 0)), ((W, 0), (W, H)), ((W, H), (0, H)), ((0, H), (0, 0))):
        b.line("Edge.Cuts", q, r, 0.1)
    port, sma, c8c, fuse = P(p["port_x"], p["port_z"]), P(p["sma_x"], p["sma_z"]), P(p["c8_x"], p["c8_z"]), P(p["fuse_x"], p["fuse_z"])
    b.circle("Edge.Cuts", port, p["port_hole"] / 2, 0.1)
    b.circle("Edge.Cuts", sma, p["sma_hole"] / 2, 0.1)                  # Ø6,5 : au-delà du plus gros foret, fraisé
    cw, ch = p["c8_cut_w"] / 2, p["c8_cut_h"] / 2
    b.rounded_rect("Edge.Cuts", c8c[0] - cw, c8c[1] - ch, c8c[0] + cw, c8c[1] + ch, 0.5, 0.1)      # coins au rayon de la fraise
    fr, fh = fu["diametre"] / 2, fu["entre_plats"] / 2                  # découpe à deux plats horizontaux
    t = math.degrees(math.asin(fh / fr))
    hx = math.sqrt(fr * fr - fh * fh)
    b.arc_c("Edge.Cuts", fuse, fr, -t, t, 0.1)
    b.arc_c("Edge.Cuts", fuse, fr, 180 - t, 180 + t, 0.1)
    b.line("Edge.Cuts", (fuse[0] - hx, fuse[1] + fh), (fuse[0] + hx, fuse[1] + fh), 0.1)
    b.line("Edge.Cuts", (fuse[0] - hx, fuse[1] - fh), (fuse[0] + hx, fuse[1] - fh), 0.1)

    # Face extérieure : plaque signalétique au centre, trois repères de connecteurs. Sérigraphie seule.
    ca = (P(p["esp_x"] + p["esp_hole_in"], 0)[0] + P(p["esp_x"] + p["esp_d"] - p["esp_hole_in"], 0)[0]) / 2      # entre les vis de l'ESP32
    silk = []
    for poly in logo_polygons(10.0):
        silk.append(Polygon([(ca + x, 84.0 - y) for x, y in poly]).buffer(0))
    silk.append(text("DAB+ CLOCK RADIO", "futura", 3.4, ca, 71.6, "middle", 0.9))
    silk.append(text("MODEL %s   ·   %s" % (MODEL, VERSION), "helv", 2.3, ca, 66.2, "middle", 0.5))
    silk.append(box(ca - 24, 62.6, ca + 24, 62.8))
    silk.append(text(RATING, "helv", 2.3, ca, 57.2, "middle", 0.3))
    silk.append(text("FUSE  %s  ·  5 x 20 mm" % FUSE, "helv", 2.3, ca, 52.4, "middle", 0.3))
    silk.append(text("CAUTION  ·  DISCONNECT MAINS BEFORE OPENING", "helv", 1.8, ca, 46.6, "middle", 0.12))
    silk.append(text("AC IN", "helv", 2.3, c8c[0], c8c[1] - 15.2, "middle", 0.6))
    silk.append(text("FUSE", "helv", 2.3, fuse[0], fuse[1] + 10.2, "middle", 0.6))
    silk.append(text("ANT", "helv", 2.3, sma[0] + 7.5, sma[1] - 0.85, "start", 0.6))
    silk = unary_union(silk)
    b.geom("F.SilkS", silk)

    # Vérifications : rien de sérigraphié sous une tête de vis ni sous une pièce posée sur la face extérieure.
    heads = unary_union([disc(P(x, z), 2.75) for x, z in panel + esp + irm + dcdc + amp] + [disc(P(x, z), 2.25) for x, z in c8])
    parts = unary_union([box(c8c[0] - p["c8_body_w"] / 2, c8c[1] - p["c8_body_h"] / 2, c8c[0] + p["c8_body_w"] / 2, c8c[1] + p["c8_body_h"] / 2),
                         disc(fuse, max(p["fuse_cap_d"], p["fuse_nut"] / math.cos(math.radians(30))) / 2), disc(port, p["port_flange_d"] / 2), disc(sma, 4.6)])
    verify(b.name, [
        ("sérigraphie extérieure hors des têtes de vis", not silk.intersects(heads.buffer(0.5))),
        ("sérigraphie extérieure hors de la bride C8, du capuchon du fusible, de la collerette de l'évent et de l'écrou SMA", not silk.intersects(parts.buffer(1.0))),
        ("sérigraphie extérieure dans le panneau, à 1 mm des bords", silk.within(box(1, 1, W - 1, H - 1))),
        ("traits de sérigraphie de 0,15 mm au moins", thin_ratio(silk, 0.15) > 0.97),
    ])

    # Face intérieure : contours et noms des modules pour le montage, zone secteur, repères de fabrication.
    Q = lambda x, z: (x - X0, z - Z0)                  # repère de la face intérieure, vue de l'intérieur
    inner = []

    def outline(x, z, w, h, label, size=2.3, dz=0.0):
        a0, v0 = Q(x, z)
        inner.append(box(a0, v0, a0 + w, v0 + h).boundary.buffer(0.1))
        inner.append(text(label, "helv", size, a0 + w / 2, v0 + h / 2 - size * 0.36 + dz, "middle", 0.3))

    outline(p["esp_x"], p["esp_z"], p["esp_d"], p["esp_w"], "ESP32 AUDIO KIT  ·  35 mm STANDOFFS", 2.0, 26.0)
    outline(p["irm_x"], p["irm_z"], p["irm30_l"], p["irm30_w"], "PSU IRM-30-12ST", 2.3, -6.0)
    inner.append(text("12 V OUT", "helv", 2.0, Q(p["irm_x"] + 13, 0)[0], Q(0, p["irm_z"] + p["irm30_w"] / 2 - 0.7)[1], "start", 0.3))
    inner.append(text("AC IN", "helv", 2.0, Q(p["esp_x"] + p["esp_d"] + 2.5, 0)[0], Q(0, p["irm_z"] + p["irm30_w"] / 2 - 0.7)[1], "start", 0.3))
    outline(p["dcdc_x"], p["dcdc_z"], p["dcdc_l"], p["dcdc_w"], "DC/DC 12 V > 5 V")
    outline(p["amp_x"], p["amp_z"], p["amp_w"], p["amp_d"], "AMP", 2.3)
    outline(p["dongle_x"], p["dongle_z"], p["dongle_w"], p["dongle_d"], "DAB RECEIVER")
    mains = box(*Q(p["irm_x"] + p["irm30_l"] - 12, 13), *Q(p["larg"] - p["t_w"] - 1.5, 86))
    inner.append(mains.boundary.buffer(0.2))
    inner.append(text("MAINS", "helv", 2.6, Q(p["c8_x"], 0)[0], Q(0, 76)[1], "middle", 0.8))
    inner.append(text("100-240 V ~", "helv", 2.0, Q(p["c8_x"], 0)[0], Q(0, 71.5)[1], "middle", 0.3))
    inner.append(text("%s  ·  BACK PANEL  ·  %s  ·  %s  ·  ELECTRO-CREA" % (MODEL, VERSION, DATE), "helv", 2.0, 177.0, 5.4, "middle", 0.3))
    art = unary_union(inner)
    # Rien sous les perçages ni les découpes.
    clear = [disc(Q(x, z), 1.7 + 0.6) for x, z in panel + esp + irm + dcdc + amp + c8]
    clear += [disc(Q(p["port_x"], p["port_z"]), p["port_hole"] / 2 + 0.6), disc(Q(p["sma_x"], p["sma_z"]), p["sma_hole"] / 2 + 0.6),
              box(*Q(p["c8_x"] - cw - 0.6, p["c8_z"] - ch - 0.6), *Q(p["c8_x"] + cw + 0.6, p["c8_z"] + ch + 0.6)),
              disc(Q(p["fuse_x"], p["fuse_z"]), fr + 0.6)]
    art = art.difference(unary_union(clear))
    b.geom("B.SilkS", art, mirror=True)
    verify(b.name, [("sérigraphie intérieure dans le panneau", art.within(box(0.5, 0.5, W - 0.5, H - 0.5))),
                    ("traits de sérigraphie intérieure de 0,15 mm au moins", thin_ratio(art, 0.15) > 0.97)])
    return b, {"perçages Ø3,4": len(panel + esp + irm + dcdc + amp), "perçages Ø2,7": len(c8)}


# ------------------------------------------------------------------------------------- exports
def run(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("%s\n%s\n%s" % (" ".join(cmd), r.stdout[-2000:], r.stderr[-2000:]))
    return r.stdout


def export(b):
    pcb = os.path.join(HERE, b.name + ".kicad_pcb")
    b.write(pcb)
    out = os.path.join(HERE, "jlcpcb", b.name)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    run("kicad-cli", "pcb", "export", "gerbers", "-o", out + "/", "-l", "F.Cu,B.Cu,F.Mask,B.Mask,F.SilkS,B.SilkS,Edge.Cuts",
        "--subtract-soldermask", pcb)
    run("kicad-cli", "pcb", "export", "drill", "-o", out + "/", "--format", "excellon", "--excellon-units", "mm",
        "--excellon-zeros-format", "decimal", "--excellon-separate-th", pcb)
    files = sorted(os.listdir(out))
    for name in list(files):          # pas de trou métallisé : un fichier PTH vide ne sert à rien
        path = os.path.join(out, name)
        if name.endswith("-PTH.drl") and "T1C" not in open(path).read():
            os.remove(path)
            files.remove(name)
    zpath = os.path.join(HERE, "jlcpcb", b.name + ".zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for name in files:
            if not name.endswith(".gbrjob"):
                z.write(os.path.join(out, name), name)
    for side in ("top", "bottom"):
        try:
            run("kicad-cli", "pcb", "render", "-o", os.path.join(HERE, "apercu_%s_%s.png" % (b.name.split("_", 1)[1], side)),
                "--side", side, "--width", "2400", "--height", "1300", "--zoom", "1.8", "--use-board-stackup-colors", "--background", "opaque", pcb)
        except RuntimeError as e:
            print("Rendu %s impossible : %s" % (side, str(e)[:300]))
    for ext in (".kicad_prl", ".kicad_pro"):
        if os.path.exists(os.path.join(HERE, b.name + ext)):
            os.remove(os.path.join(HERE, b.name + ext))
    return files


def main():
    p, m = load()
    for build in (front, back):
        b, info = build(p, m)
        files = export(b)
        print("%s : %.1f x %.1f mm ; %s ; %d éléments ; fichiers : %s"
              % (b.name, b.W, b.H, ", ".join("%s %s" % (v, k) for k, v in info.items()), len(b.items), ", ".join(files)), flush=True)
    print("Vérifications du générateur : %d passées" % len(CHECKS), flush=True)
    for name, label, ok in CHECKS:
        print("  %s : %s" % (name, label), flush=True)


if __name__ == "__main__":
    main()
