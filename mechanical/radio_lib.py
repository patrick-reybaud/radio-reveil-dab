# -*- coding: utf-8 -*-
"""
Fonctions communes des macros FreeCAD du radio-réveil : esquisses contraintes liées à la feuille
« Params », fonctions PartDesign, primitives et conteneurs, modèles des composants (haut-parleur
Visaton FRS 8, Mean Well IRM-30-12ST, convertisseur 12 -> 5 V, ampli TPA3118, ESP32-Audio-Kit,
carte Discovery simplifiée) et export DXF des contours.

Importé par radio_reveil_tuner.py (qui le recharge à chaque exécution).
"""
import math
import os

import FreeCAD as App
import Part
import Sketcher
from FreeCAD import Vector as V

DISCO_STEP = "STM32H747I-DISCO.step"


def out_dir():
    if os.environ.get("RADIO_OUT"):
        return os.environ["RADIO_OUT"]
    try:
        return os.path.dirname(os.path.abspath(__file__))
    except NameError:
        return os.getcwd()


class Sk:
    """Esquisse contrainte dont les cotes sont des expressions de Params ; les valeurs
    numériques ne servent que de position de départ au solveur."""

    def __init__(self, body, name, support, offset=None, offset_expr=None):
        self.sk = body.newObject("Sketcher::SketchObject", name)
        self.sk.AttachmentSupport = [(support, "")]
        self.sk.MapMode = "FlatFace"
        if offset is not None:
            self.sk.AttachmentOffset = offset
        for prop, expr in (offset_expr or {}).items():
            self.sk.setExpression(".AttachmentOffset." + prop, expr)
        self.n = 0

    def c(self, *args):
        return self.sk.addConstraint(Sketcher.Constraint(*args))

    def dim(self, kind, args, value, expr):
        i = self.c(kind, *args, value)
        name = "c%d" % self.n
        self.n += 1
        self.sk.renameConstraint(i, name)
        self.sk.setExpression("Constraints." + name, expr)
        return i

    def line(self, p, q):
        return self.sk.addGeometry(Part.LineSegment(V(p[0], p[1], 0), V(q[0], q[1], 0)))

    def place(self, g, pos, x, y, ex_x, ex_y):
        if ex_x is None:
            self.c("PointOnObject", g, pos, -2)
        else:
            self.dim("DistanceX", (-1, 1, g, pos), x, ex_x)
        if ex_y is None:
            self.c("PointOnObject", g, pos, -1)
        else:
            self.dim("DistanceY", (-1, 1, g, pos), y, ex_y)

    def circle(self, x, y, d, ex_d, ex_x=None, ex_y=None):
        g = self.sk.addGeometry(Part.Circle(V(x, y, 0), V(0, 0, 1), d / 2))
        self.dim("Diameter", (g,), d, ex_d)
        self.place(g, 3, x, y, ex_x, ex_y)
        return g

    def rect(self, x0, y0, w, h, ex_x0, ex_y0, ex_w, ex_h):
        p = [(x0, y0), (x0 + w, y0), (x0 + w, y0 + h), (x0, y0 + h)]
        g = [self.line(p[i], p[(i + 1) % 4]) for i in range(4)]
        for i in range(4):
            self.c("Coincident", g[i], 2, g[(i + 1) % 4], 1)
        self.c("Horizontal", g[0]); self.c("Horizontal", g[2])
        self.c("Vertical", g[1]); self.c("Vertical", g[3])
        self.place(g[0], 1, x0, y0, ex_x0, ex_y0)
        self.dim("DistanceX", (g[0], 1, g[0], 2), w, ex_w)
        self.dim("DistanceY", (g[1], 1, g[1], 2), h, ex_h)
        return g

    def rect2(self, x0, y0, x1, y1, ex_x0, ex_y0, ex_x1, ex_y1):
        """Rectangle par deux coins opposés, chacun coté depuis l'origine."""
        p = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
        g = [self.line(p[i], p[(i + 1) % 4]) for i in range(4)]
        for i in range(4):
            self.c("Coincident", g[i], 2, g[(i + 1) % 4], 1)
        self.c("Horizontal", g[0]); self.c("Horizontal", g[2])
        self.c("Vertical", g[1]); self.c("Vertical", g[3])
        self.place(g[0], 1, x0, y0, ex_x0, ex_y0)
        self.place(g[2], 1, x1, y1, ex_x1, ex_y1)
        return g

    def polygon(self, pts, exprs):
        """Polygone fermé dont chaque sommet est coté (DistanceX, DistanceY) depuis l'origine."""
        n = len(pts)
        g = [self.line(pts[i], pts[(i + 1) % n]) for i in range(n)]
        for i in range(n):
            self.c("Coincident", g[i], 2, g[(i + 1) % n], 1)
        for i in range(n):
            self.place(g[i], 1, pts[i][0], pts[i][1], exprs[i][0], exprs[i][1])
        return g


def origin(body, role):
    return [f for f in body.Origin.OriginFeatures if f.Role == role][0]


def plane(body, name, base, angle_x, exprs):
    xy = origin(body, "XY_Plane")
    p = body.newObject("PartDesign::Plane", name)
    p.AttachmentSupport = [(xy, "")]
    p.MapMode = "FlatFace"
    p.AttachmentOffset = App.Placement(base, App.Rotation(V(1, 0, 0), angle_x))
    for prop, expr in exprs.items():
        p.setExpression(".AttachmentOffset." + prop, expr)
    return p


def pad(body, name, sketch, length, ex_len, reversed_=False):
    pd = body.newObject("PartDesign::Pad", name)
    pd.Profile = sketch
    pd.Length = length
    pd.setExpression("Length", ex_len)
    pd.Reversed = reversed_
    return pd


def pocket(body, name, sketch, length=None, ex_len=None, reversed_=False, through=False):
    pk = body.newObject("PartDesign::Pocket", name)
    pk.Profile = sketch
    if through:
        pk.Type = "ThroughAll"
        pk.SideType = "Symmetric"
    else:
        pk.Type = "Length"
        pk.Length = length
        if ex_len:
            pk.setExpression("Length", ex_len)
    pk.Reversed = reversed_
    return pk


def polar(body, name, feature, sketch, n):
    pp = body.newObject("PartDesign::PolarPattern", name)
    pp.Originals = [feature]
    pp.Axis = (sketch, ["N_Axis"])
    pp.Angle = 360
    pp.Occurrences = n
    body.Tip = pp
    return pp


def eval_expr(p, expr):
    """Valeur numérique d'une expression arithmétique « Params.a + Params.b / 2 - 3 » (géométrie initiale avant liaison)."""
    import re
    return float(eval(re.sub(r"Params\.(\w+)", lambda m: repr(p[m.group(1)]), expr), {"__builtins__": {}}, {}))


def prim(doc, part, kind, name, place, color, **dims):
    o = doc.addObject("Part::" + kind, name)
    for k, v in dims.items():
        if isinstance(v, str):
            o.setExpression(k, v)
        else:
            setattr(o, k, v)
    o.Placement = place
    part.addObject(o)
    o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = color
    return o


def at(x, y, z, axis=V(0, 0, 1), angle=0):
    return App.Placement(V(x, y, z), App.Rotation(axis, angle))


def container(doc, parent, name, place, exprs):
    part = doc.addObject("App::Part", name)
    part.Placement = place
    for prop, expr in exprs.items():
        part.setExpression(".Placement." + prop, expr)
    if parent is not None:
        parent.addObject(part)
    return part


def box_at(doc, part, name, color, ex_x, ex_y, ex_z, ex_l, ex_w, ex_h):
    o = prim(doc, part, "Box", name, at(0, 0, 0), color, Length=ex_l, Width=ex_w, Height=ex_h)
    o.setExpression(".Placement.Base.x", ex_x)
    o.setExpression(".Placement.Base.y", ex_y)
    o.setExpression(".Placement.Base.z", ex_z)
    return o


def feat(doc, part, name, shape, color):
    o = doc.addObject("Part::Feature", name)
    o.Shape = shape
    part.addObject(o)
    o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = color
    return o


def fillet_vertical(solid, r):
    return solid.makeFillet(r, [e for e in solid.Edges if abs(e.tangentAt(e.FirstParameter).z) > 0.99])


def rounded_box(l, w, h, r, pos=V(0, 0, 0)):
    return fillet_vertical(Part.makeBox(l, w, h, pos), r)


def terminal_block(doc, part, name, x, y, z, w, d, h, color=(0.2, 0.55, 0.3)):
    """Bornier à vis 2 pôles : corps + 2 têtes de vis sur le dessus."""
    s = Part.makeBox(w, d, h, V(x, y, z))
    for k in (0.25, 0.75):
        s = s.fuse(Part.makeCylinder(1.4, 0.5, V(x + k * w, y + d / 2, z + h)))
    return feat(doc, part, name, s, color)


def build_speaker(doc, hp, p):
    """Visaton FRS 8 d'après le dessin Visaton : cadre tôle carré 78 à coins r 18 (diagonale 93),
    4 lumières sur Ø84, joint mousse côté façade, saladier ajouré Ø74 -> Ø71, membrane, cache-noyau,
    bloc aimant Ø60, profondeur totale 40 ; bornes (4,8 et 2,8 mm) en bas du saladier."""
    F, rc = p["spk_frame"], p["spk_corner_r"]
    g, tf = p["spk_gasket"], p["spk_flange"] - p["spk_gasket"]
    depth, hm, rb, rm = p["spk_depth"], p["spk_mag_h"], p["spk_basket"] / 2, p["spk_mag"] / 2
    z_plate = -g - tf                      # dos de la tôle du cadre
    z_field = -(depth - hm)                # avant de la plaque de champ (Ø saladier, 1,5 mm) = fond du saladier
    steel, foam, paper, rubber = (0.16, 0.16, 0.17), (0.08, 0.08, 0.08), (0.30, 0.26, 0.22), (0.1, 0.1, 0.1)

    ring = Part.makeCylinder(F / 2 - 0.5, g, V(0, 0, -g)).cut(Part.makeCylinder(36, g, V(0, 0, -g)))
    feat(doc, hp, "HP_joint", ring, foam)

    plate = rounded_box(F, F, tf, rc, V(-F / 2, -F / 2, z_plate))
    plate = plate.cut(Part.makeCylinder(36, tf + 2, V(0, 0, z_plate - 1)))
    hr = p["spk_hole_r"]
    for sx in (-1, 1):
        for sy in (-1, 1):
            slot = Part.makeBox(4.5, 5.5, tf + 2, V(sx * hr - 2.25, sy * hr - 2.75, z_plate - 1))
            slot = fillet_vertical(slot, 2.2)
            plate = plate.cut(slot)
    feat(doc, hp, "HP_cadre", plate, steel)

    # Saladier : tronc de cône creux de la tôle du cadre à la plaque de champ, 6 fenêtres.
    hb = z_plate - z_field
    outer = Part.makeCone(rb, 37, hb, V(0, 0, z_field), V(0, 0, 1))
    inner = Part.makeCone(rb - 1.2, 35.8, hb + 2, V(0, 0, z_field - 1), V(0, 0, 1))
    basket = outer.cut(inner)
    for i in range(6):
        win = Part.makeCylinder(45, hb - 7, V(0, 0, z_field + 2), V(0, 0, 1), 42)
        win.rotate(V(0, 0, 0), V(0, 0, 1), 60 * i + 9)
        basket = basket.cut(win)
    feat(doc, hp, "HP_saladier", basket, steel)
    feat(doc, hp, "HP_plaque_champ", Part.makeCylinder(rb, 1.5, V(0, 0, z_field - 1.5)), steel)
    feat(doc, hp, "HP_aimant", Part.makeCylinder(rm, hm - 1.5 - 2, V(0, 0, -depth + 2)), (0.35, 0.35, 0.37))   # jusqu'à la plaque de champ
    feat(doc, hp, "HP_culasse", Part.makeCylinder(rm, 2, V(0, 0, -depth)), steel)

    # Membrane (cône papier), cache-noyau bombé, suspension demi-rouleau.
    z_apex, z_rim = z_field + 5.5, -3.6
    cone = Part.makeCone(11, 32.5, z_rim - z_apex, V(0, 0, z_apex), V(0, 0, 1))
    feat(doc, hp, "HP_membrane", cone, paper)
    cap = Part.makeSphere(13).translated(V(0, 0, z_apex - 6.5)).common(Part.makeBox(40, 40, 20, V(-20, -20, z_apex)))
    feat(doc, hp, "HP_cache_noyau", cap, paper)
    feat(doc, hp, "HP_suspension", Part.makeTorus(34, 1.8).translated(V(0, 0, z_rim)), rubber)

    # Bornes : plaquette isolante + cosses 4,8 et 2,8 x 0,8, en bas du saladier (tournées vers la joue gauche).
    zb = z_field + 8
    bloc = Part.makeBox(12, 4, 6, V(-6, -41, zb - 3))
    bloc = bloc.fuse(Part.makeBox(4.8, 7, 0.8, V(-5.5, -48, zb - 0.4)))
    bloc = bloc.fuse(Part.makeBox(2.8, 7, 0.8, V(2, -48, zb - 0.4)))
    bloc.rotate(V(0, 0, 0), V(0, 0, 1), -35)
    feat(doc, hp, "HP_bornes", bloc, (0.75, 0.72, 0.6))


def build_irm30(doc, part, p):
    """Mean Well IRM-30-12ST (version à bornes à vis) : corps plastique noir 80 x 39,5 x 28,5 sur une
    semelle de 91 à 4 trous Ø3,4 (entraxes 85,5 x 23) ; borniers 2 pôles à chaque bout (AC/L-N d'un
    côté, +V/-V de l'autre). Origine : coin avant-gauche de la semelle, au sol."""
    L, Lb, W, H = p["irm30_l"], p["irm30_body"], p["irm30_w"], p["irm30_h"]
    black = (0.1, 0.1, 0.1)
    base = rounded_box(L, W, 2, 2.5)
    for ex in (p["irm30_hole_x"], L - p["irm30_hole_x"]):
        for ey in (W / 2 - p["irm30_hole_dy"], W / 2 + p["irm30_hole_dy"]):
            base = base.cut(Part.makeCylinder(p["irm30_hole"] / 2, 4, V(ex, ey, -1)))
    feat(doc, part, "IRM30_semelle", base, black)
    body = rounded_box(Lb, W, H - 2, 3, V((L - Lb) / 2, 0, 2))
    feat(doc, part, "IRM30_corps", body, black)
    for name, x in (("IRM30_bornier_AC", L - 6.5), ("IRM30_bornier_DC", 0.5)):
        terminal_block(doc, part, name, x, W / 2 - 5, 2, 6, 10, 9)


def build_dcdc(doc, part, p):
    """Convertisseur Bauer 12 -> 5 V : bloc résine noir, deux pattes percées, 4 fils (12 V rouge/noir
    d'un côté, 5 V jaune/noir de l'autre, amorces de 15 mm). Origine : coin avant-gauche, dessous."""
    L, Lb, W, H = p["dcdc_l"], p["dcdc_body"], p["dcdc_w"], p["dcdc_h"]
    ears = Part.makeBox(L, W - 8, 1.5, V(0, 4, 0))
    for x in (2.2, L - 2.2):
        ears = ears.cut(Part.makeCylinder(1.6, 3, V(x, W / 2, -1)))
    feat(doc, part, "DCDC_pattes", ears, (0.1, 0.1, 0.1))
    feat(doc, part, "DCDC_corps", rounded_box(Lb, W, H, 2, V((L - Lb) / 2, 0, 0)), (0.12, 0.12, 0.12))
    for i, (x, col) in enumerate(((0, (0.8, 0.1, 0.1)), (0, (0.1, 0.1, 0.1)), (1, (0.85, 0.75, 0.1)), (1, (0.1, 0.1, 0.1)))):
        y = W / 2 + (-3 if i % 2 == 0 else 3)
        x0 = (L - Lb) / 2 - 15 if x == 0 else (L + Lb) / 2
        feat(doc, part, "DCDC_fil%d" % i, Part.makeCylinder(1.0, 15, V(x0, y, H / 2), V(1, 0, 0)), col)


def build_ampli(doc, part, p):
    """Module TPA3118 PBTL : PCB bleu, puce + self, 2 borniers (alimentation, HP). Origine : coin avant-gauche, au sol."""
    W, D, H = p["amp_w"], p["amp_d"], p["amp_h"]
    feat(doc, part, "Ampli_PCB", Part.makeBox(W, D, 1.6), (0.15, 0.3, 0.55))
    feat(doc, part, "Ampli_composants", Part.makeBox(W - 10, D - 18, H - 1.6 - 2, V(5, 9, 1.6)), (0.2, 0.2, 0.22))
    terminal_block(doc, part, "Ampli_bornier_alim", 3, D - 8, 1.6, 10, 7.5, H - 1.6)
    terminal_block(doc, part, "Ampli_bornier_HP", W - 13, D - 8, 1.6, 10, 7.5, H - 1.6)


def build_esp32(doc, part, p):
    """ESP32-Audio-Kit : PCB sur 4 entretoises, module ESP32-A1S (32 x 19 x 3) dont l'antenne dépasse
    côté joue gauche, deux prises jack 3,5, rangée de boutons, prise micro-USB. Origine : bout de
    l'antenne, avant, au sol."""
    a, W, D, tp, so, hi = p["esp_ant"], p["esp_w"], p["esp_d"], p["esp_t"], p["esp_standoff"], p["esp_hole_in"]
    blue, nylon, metal, black = (0.1, 0.12, 0.35), (0.9, 0.9, 0.85), (0.72, 0.72, 0.75), (0.08, 0.08, 0.08)
    pcb = Part.makeBox(W, D, tp, V(a, 0, so))
    for ex in (a + hi, a + W - hi):
        for ey in (hi, D - hi):
            pcb = pcb.cut(Part.makeCylinder(p["esp_hole"] / 2, tp + 2, V(ex, ey, so - 1)))
            feat(doc, part, "ESP_entretoise_%.0f_%.0f" % (ex, ey), Part.makeCylinder(2.5, so, V(ex, ey, 0)), nylon)
    feat(doc, part, "ESP_PCB", pcb, blue)
    z = so + tp
    # Module A1S : blindage métal + antenne PCB qui dépasse du bord gauche.
    feat(doc, part, "ESP_A1S_blindage", Part.makeBox(19, 24, 3, V(a + 2, D / 2 - 12, z)), metal)
    feat(doc, part, "ESP_A1S_antenne", Part.makeBox(a + 2, 19, 1, V(0, D / 2 - 9.5, z)), (0.1, 0.3, 0.15))
    for i in range(2):
        feat(doc, part, "ESP_jack%d" % i, Part.makeBox(12, 6, 5.5, V(a + W - 12, 14 + 12 * i, z)), black)
    feat(doc, part, "ESP_boutons", Part.makeBox(36, 5, p["esp_comp"] - 1, V(a + 26, D - 9, z)), black)
    feat(doc, part, "ESP_microUSB", Part.makeBox(8, 6, 3, V(a + W - 8, D - 24, z)), metal)
    feat(doc, part, "ESP_composants", Part.makeBox(24, 30, 2.5, V(a + 28, 22, z)), (0.2, 0.2, 0.22))


def build_disco_simple(doc, part):
    green, black, grey = (0.10, 0.35, 0.15), (0.12, 0.12, 0.12), (0.35, 0.35, 0.35)
    t = 1.5748
    prim(doc, part, "Box", "MB1248_PCB", at(-63.5, 0, -44), green, Length=127, Width=t, Height=88)
    prim(doc, part, "Box", "MB1248_composants_dos", at(-60, t, -41), grey, Length=120, Width=10.5748 - t, Height=82)
    prim(doc, part, "Box", "MB1166_PCB", at(-63.5, -9.5748, -44), green, Length=127, Width=t, Height=59.74)
    prim(doc, part, "Box", "MB1166_verre", at(-53.93, -13.1748, -44), black, Length=106.66, Width=3.6, Height=59.73)
    prim(doc, part, "Box", "Bouton_B1", at(35.8, -10.06, 33), (0.1, 0.3, 0.8), Length=6, Width=10.06, Height=6)


def face_outline(body, plane_obj, extra=()):
    """Contour 2D d'un panneau : arêtes de la face extérieure du corps, dans le repère du plan."""
    inv = plane_obj.getGlobalPlacement().inverse()
    n = plane_obj.getGlobalPlacement().Rotation.multVec(V(0, 0, 1))
    faces = [f for f in body.Shape.Faces if f.Surface.isPlanar() if abs(f.normalAt(0, 0).dot(n)) > 0.999]
    top = max(faces, key=lambda f: f.CenterOfMass.dot(n))
    segs = []
    for e in top.Edges:
        pts = [inv.multVec(q) for q in e.discretize(Deflection=0.05)]
        segs += [((a.x, a.y), (b.x, b.y)) for a, b in zip(pts, pts[1:])]
    return segs


def write_dxf(path, profiles, step, names=None):
    lines = ["0", "SECTION", "2", "ENTITIES"]
    for k, segs in enumerate(profiles):
        layer = names[k] if names else "profil_%d" % k
        for (x0, y0), (x1, y1) in segs:
            lines += ["0", "LINE", "8", layer, "10", "%.3f" % (x0 + k * step), "20", "%.3f" % y0,
                      "11", "%.3f" % (x1 + k * step), "21", "%.3f" % y1]
    lines += ["0", "ENDSEC", "0", "EOF"]
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
