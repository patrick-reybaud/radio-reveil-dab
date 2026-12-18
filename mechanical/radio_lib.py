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

    def rounded_rect(self, x0, y0, x1, y1, r, ex_x0, ex_y0, ex_x1, ex_y1, ex_r):
        """Four lines and four true circular arcs; endpoints and radii linked to Params."""
        pts=[(x0+r,y0),(x1-r,y0),(x1,y0+r),(x1,y1-r),
             (x1-r,y1),(x0+r,y1),(x0,y1-r),(x0,y0+r)]
        ex=[(ex_x0+' + '+ex_r,ex_y0),(ex_x1+' - '+ex_r,ex_y0),
            (ex_x1,ex_y0+' + '+ex_r),(ex_x1,ex_y1+' - '+ex_r),
            (ex_x1+' - '+ex_r,ex_y1),(ex_x0+' + '+ex_r,ex_y1),
            (ex_x0,ex_y1+' - '+ex_r),(ex_x0,ex_y0+' + '+ex_r)]
        lines=[]
        for i in range(0,8,2):
            g=self.line(pts[i],pts[i+1]);lines.append(g)
            self.place(g,1,*pts[i],*ex[i]);self.place(g,2,*pts[i+1],*ex[i+1])
        centers=[(x1-r,y0+r),(x1-r,y1-r),(x0+r,y1-r),(x0+r,y0+r)]
        for i,(cx,cy) in enumerate(centers):
            start=-math.pi/2+i*math.pi/2
            arc=self.sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(cx,cy,0),V(0,0,1),r),start,start+math.pi/2))
            self.c('Coincident',lines[i],2,arc,1)
            self.c('Coincident',arc,2,lines[(i+1)%4],1)
            self.dim('Radius',(arc,),r,ex_r)

    def flatted_circle(self, cx, cy, d, flat, ex_cx, ex_cy, ex_d, ex_flat):
        """Cercle Ø d tronqué par deux plats horizontaux distants de flat (découpe « double D ») :
        deux arcs de même centre et deux cordes, centre, Ø et cote entre plats liés à Params."""
        r, h = d / 2, flat / 2
        a, t = math.sqrt(r * r - h * h), math.asin(h / r)
        bottom = self.line((cx - a, cy - h), (cx + a, cy - h))
        top = self.line((cx + a, cy + h), (cx - a, cy + h))
        circ = Part.Circle(V(cx, cy, 0), V(0, 0, 1), r)
        right = self.sk.addGeometry(Part.ArcOfCircle(circ, -t, t))
        left = self.sk.addGeometry(Part.ArcOfCircle(circ, math.pi - t, math.pi + t))
        self.c("Coincident", bottom, 2, right, 1); self.c("Coincident", right, 2, top, 1)
        self.c("Coincident", top, 2, left, 1); self.c("Coincident", left, 2, bottom, 1)
        self.c("Horizontal", bottom); self.c("Horizontal", top)
        self.place(right, 3, cx, cy, ex_cx, ex_cy)
        self.c("Coincident", left, 3, right, 3)
        self.dim("Radius", (right,), r, "(%s) / 2" % ex_d)
        self.c("Equal", right, left)
        self.dim("DistanceY", (-1, 1, bottom, 1), cy - h, "%s - (%s) / 2" % (ex_cy, ex_flat))
        self.dim("DistanceY", (-1, 1, top, 1), cy + h, "%s + (%s) / 2" % (ex_cy, ex_flat))
        return bottom, top, right, left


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


WOOD_COLOR = (.66, .46, .26)      # teck huilé (chêne jusqu'au 13/12/2026 : .80, .62, .38)


def style_document(doc):
    """Shared GUI styling; distinguish PCB, glass and component envelopes in the source STEP.
    The source is monochrome. These colours are display aids, not extra mechanical detail.
    """
    for o in doc.Objects:
        if not o.ViewObject:
            continue
        if hasattr(o, 'Couleur'):
            o.ViewObject.ShapeColor = o.Couleur[:3]
        if o.TypeId in ('PartDesign::Body', 'Part::Feature', 'Part::Box', 'Part::Cylinder', 'Part::Prism'):
            o.ViewObject.DisplayMode = 'Flat Lines'
            if hasattr(o.ViewObject, 'LineWidth'):
                o.ViewObject.LineWidth = 1.0
        if '_JLCPCB_' in o.Name and not o.Name.endswith('_FR4'):
            # Cuivre, vernis et sérigraphie des circuits JLCPCB : sans arêtes, sinon le décor se noie dans les traits.
            o.ViewObject.DisplayMode = 'Shaded'
        if o.TypeId in ('Sketcher::SketchObject', 'PartDesign::Plane'):
            o.Visibility = False
        if o.TypeId == 'PartDesign::Body':
            o.ViewObject.ShapeColor = WOOD_COLOR if o.Name in ('Dessus', 'Dessous', 'Cote_G', 'Cote_D') else (.13, .13, .14)
        if o.TypeId == 'Part::Feature' and o.Label.startswith(('MB1248', 'MB1166')):
            colors = []
            for f in o.Shape.Faces:
                b, c = f.BoundBox, f.CenterOfMass
                if o.Label.startswith('MB1248'):
                    col = (.10, .35, .15) if b.YMin >= -.001 and b.YMax <= 1.576 else (.15, .16, .18)
                    if b.YMin < -1 and c.z > 31 and 35 < c.x < 42:
                        col = (.10, .35, .85)
                else:
                    col = (.08, .09, .11) if b.YMin < -9.576 else (.08, .32, .16)
                colors.append(col)
            o.ViewObject.DiffuseColor = colors
            o.ViewObject.DisplayMode = 'Flat Lines'
        if o.Name == 'Capot_secteur':
            o.ViewObject.Transparency = 65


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
    """Mean Well IRM-30-12ST (version à bornes à vis) : corps plastique noir nominal 69,5 x 39,5, enveloppe totale de hauteur 28,5 sur une
    semelle de 91 à 4 trous Ø3,5 (entraxes 80 x 23, relevés le 06/12/2026) ; borniers 2 pôles à chaque bout (AC/L-N d'un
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
    for name, x in (("IRM30_bornier_AC", L - 10), ("IRM30_bornier_DC", 0)):
        terminal_block(doc, part, name, x, W / 2 - 6, 2, 10, 12, 9)


def build_dcdc(doc, part, p):
    """Convertisseur Bauer 12 -> 5 V : bloc résine noir, deux pattes à encoche, 4 fils (12 V rouge/noir
    d'un côté, 5 V jaune/noir de l'autre, amorces de 15 mm). Origine : coin avant-gauche, dessous.
    Encoches relevées le 06/12/2026 : largeur dcdc_notch, ouvertes au bout des pattes, une vis s'y
    place à un entraxe de dcdc_pitch_min (fond de l'encoche) à dcdc_pitch_max. Le corps, la
    longueur hors tout et l'épaisseur des pattes restent à mesurer."""
    L, Lb, W, H = p["dcdc_l"], p["dcdc_body"], p["dcdc_w"], p["dcdc_h"]
    n, te = p["dcdc_notch"], p["dcdc_ear_t"]
    ears = Part.makeBox(L, W - 8, te, V(0, 4, 0))
    for s in (-1, 1):
        xc = L / 2 + s * p["dcdc_pitch_min"] / 2          # fond de l'encoche : entraxe mini
        x_end = L / 2 + s * (L / 2 + 1)                    # au-delà du bout de la patte
        slot = Part.makeCylinder(n / 2, te + 2, V(xc, W / 2, -1))
        slot = slot.fuse(Part.makeBox(abs(x_end - xc), n, te + 2, V(min(xc, x_end), W / 2 - n / 2, -1)))
        ears = ears.cut(slot)
    feat(doc, part, "DCDC_pattes", ears, (0.1, 0.1, 0.1))
    feat(doc, part, "DCDC_corps", rounded_box(Lb, W, H, 2, V((L - Lb) / 2, 0, 0)), (0.12, 0.12, 0.12))
    for i, (x, col) in enumerate(((0, (0.8, 0.1, 0.1)), (0, (0.1, 0.1, 0.1)), (1, (0.85, 0.75, 0.1)), (1, (0.1, 0.1, 0.1)))):
        y = W / 2 + (-3 if i % 2 == 0 else 3)
        x0 = (L - Lb) / 2 - 15 if x == 0 else (L + Lb) / 2
        feat(doc, part, "DCDC_fil%d" % i, Part.makeCylinder(1.0, 15, V(x0, y, H / 2), V(1, 0, 0)), col)


def build_ampli(doc, part, p):
    """Module TPA3118 PBTL : PCB bleu, puce + self, 2 borniers (alimentation, HP). Origine : coin avant-gauche, au sol.
    4 trous Ø amp_hole aux entraxes amp_pitch_x x amp_pitch_z relevés le 06/12/2026, motif centré
    sur le contour du PCB, qui reste à mesurer."""
    W, D, H = p["amp_w"], p["amp_d"], p["amp_h"]
    pcb = Part.makeBox(W, D, 1.6)
    for sx in (-1, 1):
        for sy in (-1, 1):
            pcb = pcb.cut(Part.makeCylinder(p["amp_hole"] / 2, 3.6, V(W / 2 + sx * p["amp_pitch_x"] / 2, D / 2 + sy * p["amp_pitch_z"] / 2, -1)))
    feat(doc, part, "Ampli_PCB", pcb, (0.15, 0.3, 0.55))
    feat(doc, part, "Ampli_composants", Part.makeBox(W - 10, D - 18, H - 1.6 - 2, V(5, 9, 1.6)), (0.2, 0.2, 0.22))
    terminal_block(doc, part, "Ampli_bornier_alim", 3, D - 8, 1.6, 10, 7.5, H - 1.6)
    terminal_block(doc, part, "Ampli_bornier_HP", W - 13, D - 8, 1.6, 10, 7.5, H - 1.6)


# ESP32-Audio-Kit V2.2 (Ai-Thinker) : implantation reprise du relevé du projet MAPA,
# Workspace_MAPA/MAPA_mechanicals/board/generate.py (commit e800d5b). Le contour 82 x 68 et les
# 4 trous (entraxes 75 x 61, à 3,5 mm des bords) y sont mesurés sur une carte le 26/11/2026 : ils
# sont dans la feuille Params (esp_d, esp_w, esp_hole_in). Les composants ci-dessous sont relevés
# sur photo ou sur un boîtier imprimé (± 0,5 mm ; les micro-USB varient d'environ 1,6 mm selon le
# lot) et les hauteurs sont en partie estimées.
# Repère de la carte : vue de dessus, origine au coin avant gauche du PCB, x vers la droite, y vers
# l'arrière (boutons devant, antenne derrière), z au-dessus de la face des composants.
AUDIOKIT = {
    "module": (30.6, 49.4, 42.0),            # ESP32-A1S : x0, x1, y0 ; il finit à esp_w + esp_ant
    "module_h": 3.0, "antenna_len": 8.0,     # antenne imprimée : les 8 derniers mm du module
    # Connecteurs latéraux : nom, centre en y, bas et haut en z, demi-largeur en y.
    "left": [("ESP_USB_UART", 37.6, 0.5, 3.1, 3.75), ("ESP_USB_POWER", 23.3, 0.5, 3.1, 3.75)],
    "usb_x": (-0.5, 5.5),                    # les micro-USB dépassent de 0,5 mm du bord gauche
    "microsd": (0.0, 15.0, 45.3, 59.3, 2.0),  # x0, x1, y0, y1, h : carte insérée par le bord gauche
    "jacks": [("ESP_jack_casque", 55.2), ("ESP_jack_ligne", 44.6)],   # centre en y, bord droit
    "jack_body": (7.5, 7.0, 6.0), "jack_axis_z": 3.0, "jack_d": 6.0, "jack_over": 2.5,
    # Embases verticales (fiche par le dessus) et autres composants : nom, x0, x1, y0, y1, h.
    "blocks": [("ESP_BAT", 0.0, 6.2, 8.9, 17.3, 7.0), ("ESP_HP_droit", 75.5, 82.2, 30.5, 38.3, 7.0),
               ("ESP_HP_gauche", 75.6, 82.2, 20.6, 28.6, 7.0), ("ESP_DIP", 26.9, 40.9, 26.4, 38.3, 3.5),
               ("ESP_JTAG", 9.4, 19.3, 64.5, 67.0, 3.0)],
    "gpio": (55.8, 73.4, 62.3, 67.4),         # barrette 2 x 7, hauteur esp_comp
    "buttons": (10.8, 8.4, 8, 4.0, 6.0, 5.0),  # x du premier, pas, nombre, y, côté, hauteur
    "mics": [(33.5, 16.3), (69.7, 16.6)], "mic_d": 9.0, "mic_h": 5.0,
}


def audiokit_holes(p):
    """Les 4 trous du PCB dans le repère de la carte, dans l'ordre des perçages du dos : en haut à
    gauche, en haut à droite, en bas à gauche, en bas à droite (antenne en haut)."""
    D, W, hi = p["esp_d"], p["esp_w"], p["esp_hole_in"]
    return [(x, y) for y in (W - hi, hi) for x in (hi, D - hi)]


def build_esp32(doc, part, p):
    """ESP32-Audio-Kit V2.2 d'après le relevé MAPA (AUDIOKIT) : PCB 82 x 68 à coins arrondis sur
    4 entretoises M3, module ESP32-A1S dont l'antenne dépasse à l'arrière, connecteurs et boutons à
    leur place réelle. Les pièces sont dessinées dans le repère de la carte puis posées dans celui
    du conteneur : origine au bout de l'antenne, X de l'antenne vers les boutons, Y le long de la
    carte (micro-USB en Y = 0, jacks en Y = esp_d), Z = 0 sur le panneau qui porte les entretoises."""
    a, W, D, tp, so = p["esp_ant"], p["esp_w"], p["esp_d"], p["esp_t"], p["esp_standoff"]
    blue, nylon, metal, black = (0.1, 0.12, 0.35), (0.9, 0.9, 0.85), (0.72, 0.72, 0.75), (0.08, 0.08, 0.08)
    grey, white, K = (0.2, 0.2, 0.22), (0.92, 0.92, 0.9), AUDIOKIT
    place = App.Placement(V(a + W, 0, so + tp), App.Rotation(V(0, 0, 1), 90))

    def add(name, shape, color):
        o = feat(doc, part, name, shape, color)
        o.Placement = place
        return o

    def box(x0, x1, y0, y1, z0, z1):
        return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))

    pcb = rounded_box(D, W, tp, p["esp_r"], V(0, 0, -tp))
    for i, (x, y) in enumerate(audiokit_holes(p)):
        pcb = pcb.cut(Part.makeCylinder(p["esp_hole"] / 2, tp + 2, V(x, y, -tp - 1)))
        tube = Part.makeCylinder(p["esp_so_d"] / 2, so, V(x, y, -tp - so)).cut(Part.makeCylinder(1.25, so + 2, V(x, y, -tp - so - 1)))
        add("ESP_entretoise%d" % i, tube, nylon)
    add("ESP_PCB", pcb, blue)
    # Module A1S : blindage métallique, puis antenne imprimée qui dépasse du bord arrière du PCB.
    x0, x1, y0 = K["module"]
    y_ant = W + a - K["antenna_len"]
    add("ESP_A1S_blindage", box(x0, x1, y0, y_ant, 0, K["module_h"]), metal)
    add("ESP_A1S_antenne", box(x0, x1, y_ant, W + a, 0, 1), (0.1, 0.3, 0.15))
    # Bord gauche : micro-USB (console et alimentation) et microSD. Bord droit : jacks 3,5 mm.
    for name, c, z0, z1, hw in K["left"]:
        add(name, box(K["usb_x"][0], K["usb_x"][1], c - hw, c + hw, z0, z1), metal)
    add("ESP_microSD", box(K["microsd"][0], K["microsd"][1], K["microsd"][2], K["microsd"][3], 0, K["microsd"][4]), metal)
    bl, bw, bh = K["jack_body"]
    for name, c in K["jacks"]:
        barrel = Part.makeCylinder(K["jack_d"] / 2, K["jack_over"], V(D, c, K["jack_axis_z"]), V(1, 0, 0))
        add(name, box(D - bl, D, c - bw / 2, c + bw / 2, 0, bh).fuse(barrel), black)
    for name, bx0, bx1, by0, by1, h in K["blocks"]:
        add(name, box(bx0, bx1, by0, by1, 0, h), grey if name in ("ESP_DIP", "ESP_JTAG") else white)
    add("ESP_GPIO", box(K["gpio"][0], K["gpio"][1], K["gpio"][2], K["gpio"][3], 0, p["esp_comp"]), black)
    bx, pitch, n, by, side, h = K["buttons"]
    add("ESP_boutons", Part.makeCompound([box(bx + i * pitch - side / 2, bx + i * pitch + side / 2, by - side / 2, by + side / 2, 0, h)
                                          for i in range(n)]), black)
    add("ESP_micros", Part.makeCompound([Part.makeCylinder(K["mic_d"] / 2, K["mic_h"], V(x, y, 0)) for x, y in K["mics"]]), black)
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'Contour 82 x 68 et trous aux entraxes 75 x 61 mesurés (relevé MAPA du 26/11/2026) ; connecteurs relevés sur '
        'photo ou boîtier imprimé, à 0,5 mm près ; micro-USB variables selon le lot ; hauteurs en partie estimées')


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
        # Flèche de 0,01 mm : les polygones inscrits ne consomment pas le jeu des découpes ajustées
        # (porte-fusible à 0,2 mm).
        pts = [inv.multVec(q) for q in e.discretize(Deflection=0.01)]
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
