# -*- coding: utf-8 -*-
"""
Radio-réveil DAB+ : boîtier paramétrique FreeCAD (Spreadsheet + Sketcher + PartDesign).

Cette macro construit une seule fois le document radio_reveil.FCStd. Ensuite, tout se
modifie dans FreeCAD :
  - les cotes sont dans la feuille « Params » : on change une cellule, puis Ctrl+R ;
  - les formes sont dans les esquisses contraintes du corps « Coque » et du corps
    « Panneau_arriere ». Toutes leurs cotes sont liées à Params.

Lancement :
  - dans FreeCAD : Macro > Macros… > Exécuter (le document s'ouvre en couleurs) ;
  - en ligne de commande :
      freecadcmd -c "exec(open('radio_reveil_boitier.py').read())"
    écrit radio_reveil.FCStd, radio_reveil.step, les gabarits DXF et les aperçus PNG.

Repère : X = largeur, Y = profondeur (0 = arête avant), Z = hauteur. La face inclinée
porte l'écran et les haut-parleurs ; le dessus est plat, juste au-dessus de la carte. Le
dos vertical reçoit un panneau amovible. L'alimentation USB-C traverse la joue droite,
l'embase d'antenne SMA la joue gauche. Le bouton bleu de la carte s'actionne par un
poussoir qui traverse la paroi inclinée.

Carte STM32H747I-DISCO : modèle STEP STM32H747I-DISCO.step, converti depuis l'assemblage
SolidWorks « Cutter HMI Board » (MB1248 + MB1166 + entretoises + vis). Son repère :
X = largeur, Y = épaisseur (négatif côté écran), Z = hauteur, origine au centre du PCB
principal, sur sa face côté écran. Sans ce fichier, des volumes simplifiés aux mêmes cotes
le remplacent.
"""
import math
import os

import FreeCAD as App
import Part
import Sketcher
from FreeCAD import Vector as V

DOC_NAME = "RadioReveil"
DISCO_STEP = "STM32H747I-DISCO.step"

# ---------------------------------------------------------------------------
# Feuille de paramètres : (alias, valeur ou formule, commentaire)
# Les formules sont recalculées par FreeCAD. Les angles sont en degrés et les
# longueurs en mm.
# ---------------------------------------------------------------------------
PARAMS = [
    ("# Forme", None, ""),
    ("alpha", "55", "pente de la face écran / horizontale (°)"),
    ("ts", "26", "épaisseur d'une tranche de bambou"),
    ("tf", "8", "épaisseur de la paroi inclinée"),
    ("tb", "12", "épaisseur du fond"),
    ("bp", "6", "épaisseur du panneau arrière"),
    ("ledge", "7", "portée de la feuillure du panneau arrière"),
    ("t_top", "12", "épaisseur du dessus plat"),
    ("nose_cut", "3", "méplat de l'arête avant"),
    ("larg_min", "364", "largeur visée : format allongé (arrondie aux tranches)"),
    ("# Carte STM32H747I-DISCO (modèle SolidWorks)", None, ""),
    ("pcb_w", "127", "PCB principal MB1248, largeur"),
    ("pcb_h", "88", "PCB principal, hauteur"),
    ("pcb_t", "1.5748", "épaisseur des PCB"),
    ("conn_over", "2.5", "connecteur qui dépasse du bord droit"),
    ("glass_to_pcb", "13.1748", "face du verre LCD -> face avant du PCB principal"),
    ("back_comp", "9", "composants au dos du PCB principal"),
    ("act_w", "87.16", "zone active LCD, largeur"),
    ("act_h", "52.72", "zone active LCD, hauteur"),
    ("act_dx", "-0.6", "centre zone active / centre PCB, en X"),
    ("act_dy", "-14.13", "centre zone active / centre PCB, le long de la pente"),
    ("edge_margin", "8", "dégagement au-dessus de la carte"),
    ("disco_rot", "0", "orientation de la carte : 0 = écran en bas de la carte, 180 = en haut"),
    ("# Bouton bleu B1 de la carte (USER / Wakeup), actionné par un poussoir", None, ""),
    ("btn_bx", "38.8", "centre du bouton / centre du PCB, en X (l'autre bouton est à 51,13)"),
    ("btn_bz", "36", "centre du bouton / centre du PCB, en Z"),
    ("btn_cap", "10.06", "haut du capuchon / face avant du PCB"),
    ("plunger_d", "7", "poussoir, diamètre de la tige"),
    ("plunger_collar", "11", "poussoir, collerette intérieure (retient la tige)"),
    ("plunger_proud", "1.5", "poussoir, saillie hors de la face"),
    ("# Fenêtre écran", None, ""),
    ("win_margin", "1", "fenêtre = zone active + marge"),
    ("bevel", "45", "chanfrein de la fenêtre (°)"),
    ("# Haut-parleurs 2\"", None, ""),
    ("spk_frame", "50", "cadre carré"),
    ("spk_pitch", "41", "entraxe des vis"),
    ("spk_mag", "45.5", "diamètre de l'aimant"),
    ("spk_h", "23", "profondeur totale"),
    ("spk_gap", "4", "jeu HP / joue et HP / carte"),
    ("grille_hole", "4", "diamètre des trous de grille"),
    ("grille_pitch", "6", "pas radial des couronnes de trous"),
    ("# Électronique annexe", None, ""),
    ("amp_l", "52", "ampli TALENTEC"), ("amp_w", "31.5", ""), ("amp_h", "15", ""),
    ("dongle_l", "70", "dongle C100 [À MESURER]"), ("dongle_w", "22", ""), ("dongle_h", "10", ""),
    ("conn_back", "24", "embases des joues : axe / face intérieure du panneau arrière"),
    ("conn_up", "20", "embases des joues : axe / dessus du fond"),
    ("side_wall", "5", "paroi de la joue laissée au droit des embases"),
    ("cbore_d", "22", "lamage intérieur des embases (écrou + clé)"),
    ("sma_hole", "6.5", "perçage embase SMA femelle"),
    ("feet_d", "10", "patins"),
    ("# Valeurs calculées (ne pas modifier)", None, ""),
    ("d_stack", "=tf + glass_to_pcb + pcb_t + back_comp + 0.1", "profondeur de l'empilement carte"),
    ("s0", "=(tb + 2 + d_stack * cos(alpha)) / sin(alpha)", "bas de la carte, le long de la pente"),
    ("s_c", "=s0 + pcb_h / 2", "centre du PCB, le long de la pente"),
    ("flip", "=cos(disco_rot)", "1 ou -1 selon l'orientation de la carte"),
    ("win_s", "=s_c + flip * act_dy", "centre de l'écran, le long de la pente"),
    ("prof", "=ceil((s0 + pcb_h + edge_margin) * cos(alpha) + d_stack * sin(alpha) + bp + 2)", "profondeur"),
    ("haut", "=prof * tan(alpha)", "hauteur du triangle complet (sans le dessus plat)"),
    ("haut_ext", "=ceil((s0 + pcb_h + edge_margin) * sin(alpha) + t_top)", "hauteur : dessus plat au-dessus de la carte"),
    ("n_tranches", "=max(ceil((pcb_w + 2 * conn_over + 4 * spk_gap + 2 * spk_frame + 2 * ts) / ts); ceil(larg_min / ts))", ""),
    ("larg", "=n_tranches * ts", "largeur"),
    ("spk_x", "=(ts + larg / 2 - pcb_w / 2 - conn_over) / 2", "axe du HP gauche : entre la joue et la carte"),
    ("win_x", "=larg / 2 + flip * act_dx", "centre de l'écran en X"),
    ("win_w", "=act_w + 2 * win_margin + 2 * tf * tan(bevel)", "fenêtre, côté extérieur"),
    ("win_h", "=act_h + 2 * win_margin + 2 * tf * tan(bevel)", ""),
    ("y_bf", "=(tb * cos(alpha) + tf) / sin(alpha)", "cavité, coin avant bas"),
    ("z_top", "=haut_ext - t_top", "cavité, dessus"),
    ("btn_x", "=larg / 2 + flip * btn_bx", "poussoir, en X"),
    ("btn_s", "=s_c + flip * btn_bz", "poussoir, le long de la pente"),
    ("gap_cap", "=glass_to_pcb - btn_cap + 0.1", "face intérieure de la paroi -> capuchon du bouton"),
    ("plunger_hole", "=plunger_d + 0.4", "perçage du poussoir"),
    ("conn_y", "=prof - bp - conn_back", "embases des joues, en Y"),
    ("conn_z", "=tb + conn_up", "embases des joues, en Z"),
]


def out_dir():
    if os.environ.get("RADIO_OUT"):
        return os.environ["RADIO_OUT"]
    try:
        return os.path.dirname(os.path.abspath(__file__))
    except NameError:
        return os.getcwd()


# ---------------------------------------------------------------------------
# Aides Sketcher
# ---------------------------------------------------------------------------
class Sk:
    """Petit outil pour construire une esquisse contrainte dont les cotes sont des
    expressions de Params. Les valeurs numériques passées servent seulement de
    position de départ au solveur."""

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

    def circle(self, x, y, d, ex_d, ex_x=None, ex_y=None):
        g = self.sk.addGeometry(Part.Circle(V(x, y, 0), V(0, 0, 1), d / 2))
        self.dim("Diameter", (g,), d, ex_d)
        self.place(g, 3, x, y, ex_x, ex_y)
        return g

    def place(self, g, pos, x, y, ex_x, ex_y):
        """Point (g, pos) placé par rapport à l'origine. Une expression None
        signifie que le point est sur l'axe correspondant."""
        if ex_x is None:
            self.c("PointOnObject", g, pos, -2)
        else:
            self.dim("DistanceX", (-1, 1, g, pos), x, ex_x)
        if ex_y is None:
            self.c("PointOnObject", g, pos, -1)
        else:
            self.dim("DistanceY", (-1, 1, g, pos), y, ex_y)

    def rect(self, x0, y0, w, h, ex_x0, ex_y0, ex_w, ex_h):
        """Rectangle de coin bas-gauche (x0, y0)."""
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


def plane(body, name, base, angle_x, exprs):
    """Plan de référence attaché au plan XY du corps, tourné de angle_x autour de X."""
    xy = origin(body, "XY_Plane")
    p = body.newObject("PartDesign::Plane", name)
    p.AttachmentSupport = [(xy, "")]
    p.MapMode = "FlatFace"
    p.AttachmentOffset = App.Placement(base, App.Rotation(V(1, 0, 0), angle_x))
    for prop, expr in exprs.items():
        p.setExpression(".AttachmentOffset." + prop, expr)
    return p


def origin(body, role):
    return [f for f in body.Origin.OriginFeatures if f.Role == role][0]


def pocket(body, name, sketch, length=None, ex_len=None, reversed_=False, taper=0.0,
           through=False):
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
    if taper:
        pk.TaperAngle = taper
    return pk


# ---------------------------------------------------------------------------
# Construction
# ---------------------------------------------------------------------------
def make_params(doc):
    ss = doc.addObject("Spreadsheet::Sheet", "Params")
    ss.set("A1", "Paramètre"); ss.set("B1", "Valeur"); ss.set("C1", "Commentaire")
    row = 2
    for alias, value, comment in PARAMS:
        if value is None:
            ss.set("A%d" % row, alias)
        else:
            ss.set("A%d" % row, alias)
            ss.set("B%d" % row, value)
            ss.setAlias("B%d" % row, alias)
            ss.set("C%d" % row, comment)
        row += 1
    ss.setColumnWidth("A", 160); ss.setColumnWidth("C", 320)
    doc.recompute()
    return ss


def build_coque(doc, p):
    body = doc.addObject("PartDesign::Body", "Coque")
    yz = origin(body, "YZ_Plane")
    xy = origin(body, "XY_Plane")
    a = math.radians(p["alpha"])
    D, H, W, ts = p["prof"], p["haut"], p["larg"], p["ts"]

    # Plans de référence : pente (repère x = largeur, y = abscisse le long de la
    # pente, z = normale sortante), dos (y = D) et plan de symétrie.
    p_pente = plane(body, "Plan_pente", V(0, 0, 0), p["alpha"],
                    {"Rotation.Angle": "Params.alpha"})
    p_dos = plane(body, "Plan_dos", V(0, D, 0), 90, {"Base.y": "Params.prof"})

    # 1. Profil des tranches : triangle rectangle tronqué par le dessus plat, méplat avant.
    s = Sk(body, "Esq_Profil", yz)
    nose, top = p["nose_cut"], p["haut_ext"]
    pts = [(nose, 0), (D, 0), (D, top), (top / math.tan(a), top), (nose, nose * math.tan(a))]
    g = [s.line(pts[i], pts[(i + 1) % 5]) for i in range(5)]
    for i in range(5):
        s.c("Coincident", g[i], 2, g[(i + 1) % 5], 1)
    s.c("Horizontal", g[0]); s.c("Vertical", g[1]); s.c("Horizontal", g[2]); s.c("Vertical", g[4])
    s.dim("Angle", (g[3],), a + math.pi, "Params.alpha + 180")   # pente, parcourue vers le bas
    s.c("PointOnObject", -1, 1, g[3])                             # la pente passe par l'arête avant
    s.c("PointOnObject", g[0], 1, -1)
    s.dim("DistanceX", (-1, 1, g[0], 1), nose, "Params.nose_cut")
    s.dim("DistanceX", (-1, 1, g[1], 1), D, "Params.prof")
    s.dim("DistanceY", (-1, 1, g[2], 1), top, "Params.haut_ext")
    pad = body.newObject("PartDesign::Pad", "Bloc")
    pad.Profile = s.sk
    pad.Length = W
    pad.setExpression("Length", "Params.larg")

    # 2. Cavité, entre les deux joues pleines : parallèle à la pente, au fond et au dessus.
    #    Elle s'arrête à l'épaisseur du panneau arrière ; la feuillure enlève ensuite la
    #    bande restante.
    s = Sk(body, "Esq_Cavite", yz, App.Placement(V(0, 0, W - ts), App.Rotation()),
           {"Base.z": "Params.larg - Params.ts"})
    zi = p["z_top"]
    yi = (p["tf"] + zi * math.cos(a)) / math.sin(a)
    q = [(p["y_bf"], p["tb"]), (D - p["bp"], p["tb"]), (D - p["bp"], zi), (yi, zi)]
    m0, m1, m3, m2 = s.line(q[0], q[1]), s.line(q[1], q[2]), s.line(q[2], q[3]), s.line(q[0], q[3])
    s.c("Coincident", m0, 1, m2, 1); s.c("Coincident", m0, 2, m1, 1)
    s.c("Coincident", m1, 2, m3, 1); s.c("Coincident", m3, 2, m2, 2)
    s.c("Horizontal", m0); s.c("Vertical", m1); s.c("Horizontal", m3)
    s.dim("Angle", (m2,), a, "Params.alpha")
    s.dim("DistanceY", (-1, 1, m0, 1), p["tb"], "Params.tb")
    s.dim("DistanceX", (-1, 1, m1, 1), D - p["bp"], "Params.prof - Params.bp")
    s.dim("DistanceY", (-1, 1, m3, 1), zi, "Params.z_top")
    s.dim("Distance", (-1, 1, m2), p["tf"], "Params.tf")
    pocket(body, "Cavite", s.sk, W - 2 * ts, "Params.larg - 2 * Params.ts")

    # 3. Feuillure du panneau arrière, et 4 avant-trous de vis dans les joues.
    s = Sk(body, "Esq_Feuillure", p_dos)
    L = p["ledge"]
    s.rect(ts - L, p["tb"] - L, W - 2 * ts + 2 * L, p["z_top"] - p["tb"] + 2 * L,
           "Params.ts - Params.ledge", "Params.tb - Params.ledge",
           "Params.larg - 2 * Params.ts + 2 * Params.ledge",
           "Params.z_top - Params.tb + 2 * Params.ledge")
    pocket(body, "Feuillure", s.sk, p["bp"], "Params.bp", reversed_=True)

    s = Sk(body, "Esq_Vis_dos", p_dos)
    for xe, ex_x in screw_x(p):
        for ze, ex_z in screw_z(p):
            s.circle(xe, ze, 2.5, "2.5", ex_x, ex_z)
    pocket(body, "Vis_dos", s.sk, p["bp"] + 15, "Params.bp + 15", reversed_=True)

    # 4. Fenêtre de l'écran, chanfreinée par la dépouille de la poche.
    s = Sk(body, "Esq_Fenetre", p_pente)
    s.rect(p["win_x"] - p["win_w"] / 2, p["win_s"] - p["win_h"] / 2, p["win_w"], p["win_h"],
           "Params.win_x - Params.win_w / 2", "Params.win_s - Params.win_h / 2",
           "Params.win_w", "Params.win_h")
    pocket(body, "Fenetre", s.sk, p["tf"] + 0.5, "Params.tf + 0.5", taper=-p["bevel"]).setExpression(
        "TaperAngle", "-Params.bevel")

    # 5. Grilles des haut-parleurs : un trou central et 3 couronnes de 6, 12 et 18
    #    trous ; puis les 4 avant-trous de vis, borgnes depuis l'intérieur.
    for side, ex_x in (("G", "Params.spk_x"), ("D", "Params.larg - Params.spk_x")):
        x = p["spk_x"] if side == "G" else W - p["spk_x"]
        at = App.Placement(V(x, p["win_s"], 0), App.Rotation())
        at_ex = {"Base.x": ex_x, "Base.y": "Params.win_s"}
        for k in range(4):
            s = Sk(body, "Esq_HP%s_couronne%d" % (side, k), p_pente, at, at_ex)
            if k == 0:
                gc = s.sk.addGeometry(Part.Circle(V(0, 0, 0), V(0, 0, 1), p["grille_hole"] / 2))
                s.dim("Diameter", (gc,), p["grille_hole"], "Params.grille_hole")
                s.c("Coincident", gc, 3, -1, 1)
            else:
                s.circle(k * p["grille_pitch"], 0, p["grille_hole"], "Params.grille_hole",
                         "%d * Params.grille_pitch" % k, None)
            pk = pocket(body, "HP%s_trous%d" % (side, k), s.sk, p["tf"] + 1, "Params.tf + 1")
            if k:
                pp = body.newObject("PartDesign::PolarPattern", "HP%s_couronne%d" % (side, k))
                pp.Originals = [pk]
                pp.Axis = (s.sk, ["N_Axis"])
                pp.Angle = 360
                pp.Occurrences = 6 * k
                body.Tip = pp   # un motif ne devient pas le Tip tout seul
        at_in = App.Placement(V(x, p["win_s"], -p["tf"]), App.Rotation())
        s = Sk(body, "Esq_HP%s_vis" % side, p_pente, at_in, dict(at_ex, **{"Base.z": "-Params.tf"}))
        h = p["spk_pitch"] / 2
        s.circle(h, h, 2.5, "2.5", "Params.spk_pitch / 2", "Params.spk_pitch / 2")
        pk = pocket(body, "HP%s_avant_trou" % side, s.sk, 6, "6", reversed_=True)
        pp = body.newObject("PartDesign::PolarPattern", "HP%s_vis" % side)
        pp.Originals = [pk]
        pp.Axis = (s.sk, ["N_Axis"])
        pp.Angle = 360
        pp.Occurrences = 4
        body.Tip = pp

    # 6. Passage du poussoir du bouton bleu de la carte.
    s = Sk(body, "Esq_Poussoir", p_pente)
    s.circle(p["btn_x"], p["btn_s"], p["plunger_hole"], "Params.plunger_hole", "Params.btn_x", "Params.btn_s")
    pocket(body, "Poussoir", s.sk, p["tf"] + 1, "Params.tf + 1")

    # 7. Embases dans les joues : antenne SMA à gauche, USB-C (double méplat) à droite. Un
    #    lamage depuis l'intérieur laisse une paroi de side_wall pour le filetage et l'écrou.
    for side in ("G", "D"):
        xw = ts if side == "G" else W - ts
        s = Sk(body, "Esq_Embase_" + side, yz, App.Placement(V(0, 0, xw), App.Rotation()),
               {"Base.z": "Params.ts" if side == "G" else "Params.larg - Params.ts"})
        if side == "G":
            s.circle(p["conn_y"], p["conn_z"], p["sma_hole"], "Params.sma_hole", "Params.conn_y", "Params.conn_z")
        else:
            usb_cut(s, p["conn_y"], p["conn_z"], "Params.conn_y", "Params.conn_z")
        pocket(body, "Embase_" + side, s.sk, ts + 1, "Params.ts + 1", reversed_=side == "D")
        s = Sk(body, "Esq_Lamage_" + side, yz, App.Placement(V(0, 0, xw), App.Rotation()),
               {"Base.z": "Params.ts" if side == "G" else "Params.larg - Params.ts"})
        s.circle(p["conn_y"], p["conn_z"], p["cbore_d"], "Params.cbore_d", "Params.conn_y", "Params.conn_z")
        pocket(body, "Lamage_" + side, s.sk, ts - p["side_wall"], "Params.ts - Params.side_wall",
               reversed_=side == "D")

    # 8. Logements des patins sous le fond.
    s = Sk(body, "Esq_Patins", xy)
    for fx, ex_x in ((ts + 15, "Params.ts + 15"), (W - ts - 15, "Params.larg - Params.ts - 15")):
        for fy, ex_y in ((p["nose_cut"] + 25, "Params.nose_cut + 25"), (D - 20, "Params.prof - 20")):
            s.circle(fx, fy, p["feet_d"], "Params.feet_d", ex_x, ex_y)
    pocket(body, "Patins", s.sk, 1, "1", reversed_=True)
    return body


def screw_x(p):
    return ((p["ts"] - p["ledge"] / 2, "Params.ts - Params.ledge / 2"),
            (p["larg"] - p["ts"] + p["ledge"] / 2, "Params.larg - Params.ts + Params.ledge / 2"))


def screw_z(p):
    return ((p["tb"] + 15, "Params.tb + 15"), (p["z_top"] - 20, "Params.z_top - 20"))


def build_panneau(doc, p):
    body = doc.addObject("PartDesign::Body", "Panneau_arriere")
    p_dos = plane(body, "Plan_dos_panneau", V(0, p["prof"], 0), 90, {"Base.y": "Params.prof"})
    ts, L, W, cl = p["ts"], p["ledge"], p["larg"], 0.3

    s = Sk(body, "Esq_Panneau", p_dos)
    s.rect(ts - L + cl, p["tb"] - L + cl, W - 2 * ts + 2 * L - 2 * cl,
           p["z_top"] - p["tb"] + 2 * L - 2 * cl,
           "Params.ts - Params.ledge + 0.3", "Params.tb - Params.ledge + 0.3",
           "Params.larg - 2 * Params.ts + 2 * Params.ledge - 0.6",
           "Params.z_top - Params.tb + 2 * Params.ledge - 0.6")
    pad = body.newObject("PartDesign::Pad", "Plaque")
    pad.Profile = s.sk
    pad.Length = p["bp"]
    pad.setExpression("Length", "Params.bp")

    s = Sk(body, "Esq_Percages", p_dos)
    for xe, ex_x in screw_x(p):
        for ze, ex_z in screw_z(p):
            s.circle(xe, ze, 3.5, "3.5", ex_x, ex_z)
    pocket(body, "Percages", s.sk, through=True)

    s = Sk(body, "Esq_Fraisures", p_dos)
    for xe, ex_x in screw_x(p):
        for ze, ex_z in screw_z(p):
            s.circle(xe, ze, 7, "7", ex_x, ex_z)
    pocket(body, "Fraisures", s.sk, 1.75, "1.75", reversed_=True, taper=45)
    return body


def usb_cut(s, ux, uz, ex_x, ex_z):
    """Découpe de l'embase USB-C : Ø11,1 avec deux méplats à 10,1 (fiche fournisseur)."""
    r = 5.55
    th = math.asin(5.05 / r)
    ar = s.sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(ux, uz, 0), V(0, 0, 1), r), -th, th))
    al = s.sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(ux, uz, 0), V(0, 0, 1), r),
                                           math.pi - th, math.pi + th))
    lt = s.line((ux + r * math.cos(th), uz + 5.05), (ux - r * math.cos(th), uz + 5.05))
    lb = s.line((ux - r * math.cos(th), uz - 5.05), (ux + r * math.cos(th), uz - 5.05))
    s.c("Coincident", ar, 3, al, 3)
    s.c("Equal", ar, al)
    s.dim("Radius", (ar,), r, "11.1 / 2")
    s.c("Coincident", ar, 2, lt, 1); s.c("Coincident", lt, 2, al, 1)
    s.c("Coincident", al, 2, lb, 1); s.c("Coincident", lb, 2, ar, 1)
    s.c("Horizontal", lt); s.c("Horizontal", lb)
    s.place(ar, 3, ux, uz, ex_x, ex_z)
    s.dim("DistanceY", (ar, 3, lt, 1), 5.05, "10.1 / 2")
    s.dim("DistanceY", (lb, 1, ar, 3), 5.05, "10.1 / 2")


# ---------------------------------------------------------------------------
# Composants (volumes simplifiés, placés par expressions)
# ---------------------------------------------------------------------------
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


def build_disco(doc, part):
    """Carte STM32H747I-DISCO, dans le repère de l'assemblage SolidWorks (mm)."""
    green, black, grey = (0.10, 0.35, 0.15), (0.12, 0.12, 0.12), (0.35, 0.35, 0.35)
    blue = (0.05, 0.10, 0.30)
    t = 1.5748
    # MB1248 : PCB 127 x 88. Les composants côté écran montent jusqu'à 5,42 mm. Au dos,
    # ils montent jusqu'à 10,57 mm depuis la face avant du PCB. Un connecteur dépasse
    # du bord droit, de X = 50,8 à 66.
    prim(doc, part, "Box", "MB1248_PCB", at(-63.5, 0, -44), green, Length=127, Width=t, Height=88)
    prim(doc, part, "Box", "MB1248_composants_avant", at(-60, -5.42, -41), grey,
         Length=105, Width=5.42, Height=82)
    prim(doc, part, "Box", "MB1248_composants_dos", at(-60, t, -41), grey,
         Length=120, Width=10.5748 - t, Height=82)
    prim(doc, part, "Box", "MB1248_connecteur_bord", at(50.79, -10.06, -16), grey,
         Length=15.21, Width=18.56, Height=16.2)
    # MB1166 : carte écran 127 x 59,74, décalée de -14,13 en Z et de -9,5748 en Y.
    prim(doc, part, "Box", "MB1166_PCB", at(-63.5, -9.5748, -44), green,
         Length=127, Width=t, Height=59.74)
    prim(doc, part, "Box", "MB1166_LCD", at(-53.93, -13.1748, -14.13 - 25.61), black,
         Length=106.66, Width=3.6, Height=51.22)
    prim(doc, part, "Box", "MB1166_LCD_2", at(-49.68, -13.1748, -14.13 - 29.86), black,
         Length=98.16, Width=3.6, Height=59.72)
    prim(doc, part, "Box", "MB1166_zone_active", at(-44.18, -13.18, -14.13 - 26.36), blue,
         Length=87.16, Width=0.2, Height=52.72)
    # Entretoises hexagonales M3 de 8 mm entre les deux cartes.
    for i, (x, z) in enumerate(((58.42, -27.19), (58.42, 10.51), (-58.42, -27.19), (-58.42, 10.51))):
        prim(doc, part, "Prism", "Entretoise%d" % (i + 1), at(x, 0, z, V(1, 0, 0), 90),
             (0.8, 0.7, 0.3), Polygon=6, Circumradius=4.5 / 1.0, Height=8)


def build_components(doc):
    g = doc.addObject("App::DocumentObjectGroup", "Composants")
    # Repère de la pente : x = largeur, y = le long de la pente, z = normale sortante.
    pente = container(doc, None, "Repere_pente", at(0, 0, 0, V(1, 0, 0), 55),
                      {"Rotation.Angle": "Params.alpha"})
    g.addObject(pente)
    # Centre du PCB sur la pente, tourné de disco_rot autour de la normale ; puis repère
    # carte -> repère pente : rotation de -90° autour de X, le verre posé à 0,1 mm de la
    # face intérieure de la paroi.
    rot = container(doc, pente, "Disco", at(0, 0, 0),
                    {"Base.x": "Params.larg / 2", "Base.y": "Params.s_c",
                     "Rotation.Angle": "Params.disco_rot"})
    disco = container(doc, rot, "Disco_carte", at(0, 0, 0, V(1, 0, 0), -90),
                      {"Base.z": "-Params.tf - 0.1 - Params.glass_to_pcb"})
    step = os.path.join(out_dir(), DISCO_STEP)
    if os.path.exists(step):
        import Import
        before = set(doc.Objects)
        Import.insert(step, doc.Name)
        for o in set(doc.Objects) - before:
            if not o.InList:
                disco.addObject(o)
        # Le STEP n'a pas de couleurs
        colors = (("MB1248", (0.10, 0.35, 0.15)), ("MB1166", (0.12, 0.12, 0.14)),
                  ("Entretoise", (0.8, 0.7, 0.3)), ("Vis", (0.7, 0.7, 0.72)))
        for o in set(doc.Objects) - before:
            for key, col in colors:
                if o.TypeId == "Part::Feature" and o.Label.startswith(key):
                    o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = col
    else:
        build_disco(doc, disco)

    for side, ex_x in (("G", "Params.spk_x"), ("D", "Params.larg - Params.spk_x")):
        hp = container(doc, pente, "HP_" + side, at(0, 0, 0),
                       {"Base.x": ex_x, "Base.y": "Params.win_s", "Base.z": "-Params.tf - 0.1"})
        prim(doc, hp, "Box", "HP_%s_cadre" % side, at(-25, -25, -3), (0.2, 0.2, 0.22),
             Length="Params.spk_frame", Width="Params.spk_frame", Height=3)
        prim(doc, hp, "Cylinder", "HP_%s_aimant" % side, at(0, 0, 0), (0.25, 0.25, 0.28),
             Radius="Params.spk_mag / 2", Height="Params.spk_h - 3")
        hp.Group[0].setExpression(".Placement.Base.x", "-Params.spk_frame / 2")
        hp.Group[0].setExpression(".Placement.Base.y", "-Params.spk_frame / 2")
        hp.Group[1].setExpression(".Placement.Base.z", "-Params.spk_h")

    # Poussoir en bois du bouton bleu : la collerette, sous la paroi, le retient ; au repos,
    # la tige s'arrête à 0,3 mm du capuchon.
    btn = container(doc, pente, "Poussoir", at(0, 0, 0),
                    {"Base.x": "Params.btn_x", "Base.y": "Params.btn_s"})
    wood = (0.62, 0.45, 0.25)
    o = prim(doc, btn, "Cylinder", "Poussoir_tige", at(0, 0, 0), wood,
             Radius="Params.plunger_d / 2", Height="Params.tf + Params.gap_cap - 0.3 + Params.plunger_proud")
    o.setExpression(".Placement.Base.z", "-Params.tf - Params.gap_cap + 0.3")
    o = prim(doc, btn, "Cylinder", "Poussoir_collerette", at(0, 0, 0), wood,
             Radius="Params.plunger_collar / 2", Height=1.5)
    o.setExpression(".Placement.Base.z", "-Params.tf - 1.5")

    fond = container(doc, None, "Fond", at(0, 0, 0), {})
    g.addObject(fond)
    o = prim(doc, fond, "Box", "Ampli", at(0, 0, 0), (0.1, 0.45, 0.2),
             Length="Params.amp_l", Width="Params.amp_w", Height="Params.amp_h")
    o.setExpression(".Placement.Base.x", "Params.larg / 2 - Params.amp_l / 2 + 30")
    o.setExpression(".Placement.Base.y", "Params.prof - Params.bp - 4 - Params.amp_w")
    o.setExpression(".Placement.Base.z", "Params.tb")
    o = prim(doc, fond, "Box", "Dongle_C100", at(0, 0, 0), (0.1, 0.1, 0.1),
             Length="Params.dongle_l", Width="Params.dongle_w", Height="Params.dongle_h")
    o.setExpression(".Placement.Base.x", "Params.ts + 12")
    o.setExpression(".Placement.Base.y", "Params.prof - Params.bp - 4 - Params.dongle_w")
    o.setExpression(".Placement.Base.z", "Params.tb")

    # Embases des joues, axe local Z vers l'extérieur : USB-C à droite (+X), SMA à gauche (-X).
    usb = container(doc, None, "USB_C", at(0, 0, 0, V(0, 1, 0), 90),
                    {"Base.x": "Params.larg", "Base.y": "Params.conn_y", "Base.z": "Params.conn_z"})
    g.addObject(usb)
    metal = (0.7, 0.7, 0.72)
    prim(doc, usb, "Cylinder", "USB_C_collerette", at(0, 0, 0), metal, Radius=6.9, Height=2)
    prim(doc, usb, "Cylinder", "USB_C_filetage", at(0, 0, -14.5), metal, Radius=5.5, Height=14.5)
    prim(doc, usb, "Cylinder", "USB_C_corps", at(0, 0, -20.5), metal, Radius=5.25, Height=6)
    o = prim(doc, usb, "Prism", "USB_C_ecrou", at(0, 0, 0), metal, Polygon=6, Circumradius=7,
             Height=3)
    o.setExpression(".Placement.Base.z", "-Params.side_wall - 3")

    sma = container(doc, None, "SMA_antenne", at(0, 0, 0, V(0, 1, 0), -90),
                    {"Base.x": "0", "Base.y": "Params.conn_y", "Base.z": "Params.conn_z"})
    g.addObject(sma)
    gold = (0.85, 0.7, 0.3)
    o = prim(doc, sma, "Cylinder", "SMA_corps", at(0, 0, 0), gold, Radius=3.2, Height="Params.side_wall + 9")
    o.setExpression(".Placement.Base.z", "-Params.side_wall - 3")
    prim(doc, sma, "Prism", "SMA_ecrou_ext", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o = prim(doc, sma, "Prism", "SMA_ecrou_int", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6,
             Height=2)
    o.setExpression(".Placement.Base.z", "-Params.side_wall - 2")
    return g


# ---------------------------------------------------------------------------
# Contrôles, exports, aperçus
# ---------------------------------------------------------------------------
def global_solids(group):
    """{nom: (forme globale, couleur, sous-ensemble)} pour chaque pièce."""
    out = {}

    def walk(o, key):
        if o.TypeId in ("App::Part", "App::DocumentObjectGroup"):
            for c in o.Group:
                walk(c, key or (None if o.Name in ("Composants", "Repere_pente", "Fond") else o.Name))
        elif hasattr(o, "Shape") and not o.Shape.isNull() and o.Shape.Volume > 0:
            s = o.Shape.copy()
            s.Placement = o.getGlobalPlacement()
            out[o.Name] = (s, tuple(getattr(o, "Couleur", (0.5, 0.5, 0.5))[:3]), key or o.Name)
    walk(group, None)
    return out


def check(coque, panneau, comps):
    msgs = []
    cross = ("USB_C", "SMA_antenne", "Poussoir")   # traversent volontairement une paroi
    for name, (s, _, key) in comps.items():
        if key in cross:
            continue
        for label, body in (("coque", coque), ("panneau", panneau)):
            v = s.common(body.Shape).Volume
            if v > 0.5:
                msgs.append("COLLISION %s / %s : %.0f mm3" % (name, label, v))
    items = list(comps.items())
    for i, (n1, (s1, _, k1)) in enumerate(items):
        for n2, (s2, _, k2) in items[i + 1:]:
            if k1 != k2 and s1.BoundBox.intersect(s2.BoundBox):
                v = s1.common(s2).Volume
                if v > 0.5:
                    msgs.append("COLLISION %s / %s : %.0f mm3" % (n1, n2, v))
    return msgs


def sketch_segments(sk):
    inv = sk.getGlobalPlacement().inverse()
    segs = []
    for e in sk.Shape.Edges:
        pts = [inv.multVec(q) for q in e.discretize(Deflection=0.05)]
        segs += [((a.x, a.y), (b.x, b.y)) for a, b in zip(pts, pts[1:])]
    return segs


def write_dxf(path, profiles, step):
    lines = ["0", "SECTION", "2", "ENTITIES"]
    for k, segs in enumerate(profiles):
        for (x0, y0), (x1, y1) in segs:
            lines += ["0", "LINE", "8", "profil_%d" % k, "10", "%.3f" % (x0 + k * step), "20",
                      "%.3f" % y0, "11", "%.3f" % (x1 + k * step), "21", "%.3f" % y1]
    lines += ["0", "ENDSEC", "0", "EOF"]
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def render(path, parts, box_, elev, azim, title):
    """Aperçu ombré (matplotlib) : parts = [(forme, couleur)]."""
    import numpy as np
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection
    W, D, H = box_
    light = np.array([-0.4, -0.7, 0.8]) / np.linalg.norm([-0.4, -0.7, 0.8])
    tris, cols = [], []
    for shape, color in parts:
        verts, faces = shape.tessellate(0.3)
        vv = np.array([[v.x, v.y, v.z] for v in verts])
        for f in faces:
            t = vv[list(f)]
            n = np.cross(t[1] - t[0], t[2] - t[0])
            ln = np.linalg.norm(n)
            k = 0.45 + 0.55 * abs(n @ light) / ln if ln > 0 else 0.7
            col = tuple(min(1, c * k) for c in color)
            stack = [t]
            while stack:   # petits triangles : le tri en profondeur se trompe moins
                t = stack.pop()
                if max(np.linalg.norm(t[i] - t[i - 1]) for i in range(3)) > 12:
                    m01, m12, m20 = (t[0] + t[1]) / 2, (t[1] + t[2]) / 2, (t[2] + t[0]) / 2
                    stack += [np.array(q) for q in ((t[0], m01, m20), (m01, t[1], m12),
                                                     (m20, m12, t[2]), (m01, m12, m20))]
                else:
                    tris.append(t)
                    cols.append(col)
    fig = plt.figure(figsize=(11, 8), dpi=110)
    ax = fig.add_subplot(projection="3d")
    ax.add_collection3d(Poly3DCollection(tris, facecolors=cols, edgecolors="none"))
    ax.set_xlim(0, W); ax.set_ylim(-40, D + 40); ax.set_zlim(0, H)
    ax.set_box_aspect((W, D + 80, H))
    ax.view_init(elev=elev, azim=azim)
    ax.set_axis_off()
    ax.set_title(title)
    fig.savefig(path, bbox_inches="tight")
    plt.close(fig)


def render_sections(path, items, cuts):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, axes = plt.subplots(1, len(cuts), figsize=(7 * len(cuts), 7), dpi=110)
    for ax, (title, x) in zip(axes, cuts):
        for shape, color in items:
            for w in shape.slice(V(1, 0, 0), x):
                for e in w.Edges:
                    q = e.discretize(Deflection=0.05)
                    ax.plot([p.y for p in q], [p.z for p in q], color=color, lw=1.6)
        ax.set_aspect("equal"); ax.grid(alpha=0.3)
        ax.set_xlabel("Y profondeur (mm)"); ax.set_ylabel("Z hauteur (mm)")
        ax.set_title("%s, X = %.0f mm" % (title, x))
    fig.savefig(path, bbox_inches="tight")
    plt.close(fig)


def export(doc, p, coque, panneau, comps):
    import Import
    d = out_dir()
    doc.saveAs(os.path.join(d, "radio_reveil.FCStd"))
    parts = [coque, panneau] + [o for o in doc.Objects if o.TypeId.startswith("Part::")]
    Import.export(parts, os.path.join(d, "radio_reveil.step"))

    prof = sketch_segments(doc.getObject("Esq_Profil"))
    cav = sketch_segments(doc.getObject("Esq_Cavite"))
    holes = {side: sketch_segments(doc.getObject("Esq_Embase_" + side))
             + sketch_segments(doc.getObject("Esq_Lamage_" + side)) for side in "GD"}
    # Joue gauche (SMA), tranche évidée, joue droite (USB-C) : vus depuis la gauche
    write_dxf(os.path.join(d, "gabarits_tranches.dxf"),
              [prof + holes["G"], prof + cav, prof + holes["D"]], p["prof"] + 30)
    write_dxf(os.path.join(d, "panneau_arriere.dxf"),
              [sketch_segments(doc.getObject("Esq_Panneau"))
               + sketch_segments(doc.getObject("Esq_Percages"))], 0)

    W, D, H, ts = p["larg"], p["prof"], p["haut_ext"], p["ts"]
    bamboo = [(0.85, 0.70, 0.45), (0.78, 0.62, 0.38)]
    slices = [(coque.Shape.common(Part.makeBox(ts, D + 2, H + 2, V(i * ts, -1, -1))), bamboo[i % 2])
              for i in range(int(round(W / ts)))]
    others = [(sh, c) for sh, c, _ in comps.values()]
    box_ = (W, D, H)
    half = [(s, c) for s, c in slices if s.BoundBox.XMin >= W / 2 - 1]
    render(os.path.join(d, "apercu_ecorche.png"), half + others, box_, 25, 125,
           "Écorché vu de dos (moitié gauche et panneau retirés)")
    render_sections(os.path.join(d, "coupes.png"),
                    [(coque.Shape, (0.75, 0.58, 0.35)), (panneau.Shape, (0.6, 0.48, 0.32))] + others,
                    [("Coupe au centre", W / 2), ("Coupe HP gauche", p["spk_x"]),
                     ("Coupe au poussoir", p["btn_x"])])


def build():
    if DOC_NAME in App.listDocuments():
        App.closeDocument(DOC_NAME)
    doc = App.newDocument(DOC_NAME)
    ss = make_params(doc)
    p = {alias: float(ss.get(alias)) for alias, value, _ in PARAMS if value is not None}
    coque = build_coque(doc, p)
    panneau = build_panneau(doc, p)
    build_components(doc)
    doc.recompute()

    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    comps = global_solids(doc.getObject("Composants"))
    report = [
        "Boîtier : L %.0f x P %.0f x H %.0f mm, pente %.0f°" % (p["larg"], p["prof"], p["haut_ext"], p["alpha"]),
        "Tranches : %d x %.0f mm (2 joues pleines + %d évidées)"
        % (p["n_tranches"], p["ts"], p["n_tranches"] - 2),
        "Volume de bois : %.2f L" % (coque.Shape.Volume / 1e6),
    ]
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += check(coque, panneau, comps) or ["Aucune collision détectée"]
    return doc, p, coque, panneau, comps, report


doc, p, coque, panneau, comps, report = build()
for line in report:
    App.Console.PrintMessage(line + "\n")
if App.GuiUp:
    import FreeCADGui as Gui
    for o in doc.Objects:
        if hasattr(o, "Couleur") and o.ViewObject:
            o.ViewObject.ShapeColor = o.Couleur[:3]
        if o.TypeId in ("Sketcher::SketchObject", "PartDesign::Plane") and o.ViewObject:
            o.ViewObject.Visibility = False
    coque.ViewObject.ShapeColor = (0.85, 0.70, 0.45)
    panneau.ViewObject.ShapeColor = (0.6, 0.48, 0.32)
    doc.saveAs(os.path.join(out_dir(), "radio_reveil.FCStd"))
    Gui.activeDocument().activeView().viewIsometric()
    Gui.SendMsgToActiveView("ViewFit")
else:
    export(doc, p, coque, panneau, comps)
