# -*- coding: utf-8 -*-
"""
Radio-réveil DAB+ : boîtier hybride FR4 + bois, format F1 (FreeCAD, Spreadsheet + Sketcher +
PartDesign).

Quatre panneaux en FR4 de 2 mm (fond, façade inclinée, dessus, dos) forment un tube de section
trapézoïdale, soudé par l'intérieur ; deux joues en bois massif, découpées en 2D, bouchent le
tube et reçoivent les vis des panneaux. La STM32H747I-DISCO est tenue par les quatre vis de
son écran, à travers la façade et deux barrettes FR4 de 1,6 mm : le verre affleure la façade.
Un haut-parleur Visaton FRS 8 à gauche, l'écran à droite, carte retournée (bouton en bas).
Le dessus coiffe la façade et le dos, le fond passe sous les deux (coupes droites, le dos reste
une trappe). Secteur 230 V : embase C8 dans la joue droite ; IRM-30-12ST (12 V, ampli TPA3118)
couché au sol derrière la carte et vissé à travers le fond ; carte d'alim (borniers, IRM-20-5
pour la carte) au sol derrière l'aimant du HP. Le fusible est volant sur le câble secteur.

Cette macro construit le document radio_reveil_hybride.FCStd ; tout se modifie ensuite dans
la feuille « Params » (Ctrl+R) et dans les esquisses.

Lancement :
  - dans FreeCAD : Macro > Macros… > Exécuter ;
  - en ligne de commande :
      freecadcmd -c "exec(open('radio_reveil_hybride.py').read())"
    écrit le FCStd, le STEP, les DXF (joues, panneaux FR4) et les aperçus PNG.

Repère : X = largeur (0 = face extérieure de la joue gauche), Y = profondeur (0 = arête avant
basse), Z = hauteur (0 = dessous du fond). Repère « pente » : x = X, y = s le long de la façade
depuis l'arête avant, z = normale sortante.

Carte STM32H747I-DISCO : modèle STEP STM32H747I-DISCO.step (repère : X largeur, Y épaisseur
négatif côté écran, Z hauteur, origine au centre du PCB principal côté écran).
"""
import math
import os

import FreeCAD as App
import Part
import Sketcher
from FreeCAD import Vector as V

DOC_NAME = "RadioReveilHybride"
DISCO_STEP = "STM32H747I-DISCO.step"

PARAMS = [
    ("# Forme", None, ""),
    ("alpha", "55", "pente de la façade / horizontale (°)"),
    ("t_fr4", "2", "épaisseur des panneaux FR4"),
    ("t_cadre", "1.6", "épaisseur des barrettes FR4 sous la façade (rondelles)"),
    ("joue", "15", "épaisseur des joues en bois"),
    ("bay_spk", "100", "largeur de la baie du haut-parleur (à gauche)"),
    ("play", "2", "jeu de chaque côté de la carte dans sa baie"),
    ("edge_margin", "8", "dégagement au-dessus de la carte"),
    ("vis_joue", "3.2", "trous des vis panneaux -> joues"),
    ("# Carte STM32H747I-DISCO (modèle SolidWorks)", None, ""),
    ("pcb_w", "127", "PCB principal MB1248, largeur"),
    ("pcb_h", "88", "PCB principal, hauteur"),
    ("pcb_t", "1.5748", "épaisseur des PCB"),
    ("conn_over", "2.5", "connecteur qui dépasse du bord du PCB (côté +X carte)"),
    ("glass_to_pcb", "13.1748", "face du verre -> face avant du PCB principal"),
    ("back_comp", "9", "composants au dos du PCB principal"),
    ("glass_x0", "-53.93", "verre, bord gauche (repère carte)"),
    ("glass_x1", "52.73", "verre, bord droit"),
    ("glass_z0", "-44", "verre, bord bas"),
    ("glass_z1", "15.73", "verre, bord haut"),
    ("pcb66_z0", "-44", "PCB écran MB1166, bord bas"),
    ("pcb66_z1", "15.74", "PCB écran, bord haut"),
    ("act_dy", "-14.13", "centre zone active / centre PCB, en Z carte"),
    ("act_dx", "-0.6", "centre zone active / centre PCB, en X carte"),
    ("screw_dx", "58.42", "vis de l'écran : X = ±screw_dx"),
    ("screw_z1", "-27.19", "vis de l'écran : Z bas"),
    ("screw_z2", "10.51", "vis de l'écran : Z haut"),
    ("screw_hole", "4.5", "perçage des vis d'écran (M4 probable) [À VÉRIFIER]"),
    ("disco_rot", "180", "orientation de la carte : 180 = écran en haut, boutons en bas"),
    ("win_clear", "0.3", "jeu fenêtre / verre"),
    ("# Bouton bleu B1, actionné par un poussoir", None, ""),
    ("btn_bx", "38.8", "centre du bouton / centre PCB, en X carte (l'autre est à 51,13)"),
    ("btn_bz", "36", "centre du bouton / centre PCB, en Z carte"),
    ("btn_cap", "10.06", "haut du capuchon / face avant du PCB"),
    ("plunger_d", "7", "poussoir, tige"),
    ("plunger_collar", "11", "poussoir, collerette intérieure"),
    ("plunger_collar_t", "0.8", "poussoir, épaisseur de la collerette"),
    ("plunger_proud", "1.5", "poussoir, saillie hors de la façade"),
    ("# Haut-parleur Visaton FRS 8 (dessin Visaton du 06.12.2012)", None, ""),
    ("spk_frame", "78", "cadre carré"),
    ("spk_corner_r", "18", "rayon des coins du cadre (diagonale 93)"),
    ("spk_cut", "73", "ouverture de la paroi (zone de grille)"),
    ("spk_depth", "40", "profondeur totale derrière la façade"),
    ("spk_flange", "4.6", "joint mousse + tôle du cadre"),
    ("spk_gasket", "2.6", "dont joint mousse (côté façade)"),
    ("spk_basket", "71", "diamètre du saladier côté aimant"),
    ("spk_mag", "60", "diamètre de l'aimant"),
    ("spk_mag_h", "15.5", "hauteur du bloc aimant (plaque de champ comprise)"),
    ("spk_hole_diag", "84", "diagonale des 4 lumières 4,5 x 5,5 (entraxe 59,4)"),
    ("spk_screw", "4.3", "trous de fixation du HP dans la façade (M4)"),
    ("grille_hole", "3", "trous de grille"),
    ("grille_pitch", "6.5", "pas radial des couronnes"),
    ("# IRM-30-12ST couché au sol, vissé à travers le fond (fiche Mean Well IRM-30, case IRM30)", None, ""),
    ("irm30_l", "91", "longueur hors tout, pattes comprises (le long de X)"),
    ("irm30_body", "80", "longueur du corps"),
    ("irm30_w", "39.5", "largeur (le long de Y)"),
    ("irm30_h", "28.5", "hauteur"),
    ("irm30_hole", "3.4", "4 trous dans les pattes"),
    ("irm30_hole_x", "2.75", "trous : distance au bout"),
    ("irm30_hole_dy", "11.5", "trous : ± par rapport à l'axe (entraxe 23)"),
    ("# IRM-20-5 à picots (fiche Mean Well IRM-20, case 219A) sur la carte d'alim", None, ""),
    ("irm20_l", "52.4", "longueur"), ("irm20_w", "27.2", "largeur"), ("irm20_h", "24", "hauteur"),
    ("irm20_pin", "3.5", "longueur des picots Ø1"),
    ("# Carte d'alim (FR4 1,6) : bornier entrée 230 V, bornier vers IRM-30, IRM-20, bornier 5 V (fusible volant sur le câble)", None, ""),
    ("carte_w", "82", "carte d'alim : largeur (X)"), ("carte_d", "34", "profondeur (Y)"), ("carte_t", "1.6", "épaisseur"),
    ("carte_standoff", "4", "entretoises sous la carte"),
    ("carte_hole", "3.2", "4 trous de fixation, à carte_hole_in des bords"), ("carte_hole_in", "4", ""),
    ("bornier_w", "7", "borniers 2 pôles pas 3,5"), ("bornier_d", "7.5", ""), ("bornier_h", "10", ""),
    ("# Ampli TPA3118 (module Hailege) au sol, baie carte, sous la carte [À MESURER]", None, ""),
    ("amp_w", "35", "TPA3118 : le long de X"), ("amp_d", "45", "le long de Y"), ("amp_h", "12", "PCB + composants"),
    ("dongle_w", "70", "dongle C100 [À MESURER]"), ("dongle_d", "22", ""), ("dongle_h", "10", ""),
    ("# Embases", None, ""),
    ("sma_hole", "6.5", "perçage SMA, joue gauche"),
    ("cbore_d", "22", "lamage intérieur de la SMA"),
    ("side_wall", "5", "bois laissé au droit de la SMA"),
    ("sma_back", "24", "axe SMA / face intérieure du dos"),
    ("sma_up", "50", "axe SMA / dessus du fond (au-dessus de la carte d'alim)"),
    ("c8_cut_w", "20", "découpe C8 dans la joue droite [À MESURER]"),
    ("c8_cut_h", "13.5", ""),
    ("c8_pitch", "28", "entraxe des 2 vis de la C8 [À MESURER]"),
    ("c8_body_w", "27", "corps de la C8 : largeur (le long de Y)"),
    ("c8_body_h", "20", "corps : hauteur"),
    ("c8_body_in", "6", "corps : saillie à l'intérieur de la joue"),
    ("c8_back", "16", "axe C8 / face intérieure du dos"),
    ("c8_up", "42", "axe C8 / dessus du fond (au-dessus de l'IRM-30)"),
    ("# Valeurs calculées (ne pas modifier)", None, ""),
    ("d_stack", "=glass_to_pcb + pcb_t + back_comp + 0.1", "profondeur de l'empilement carte depuis le verre"),
    ("s0", "=(t_fr4 + 2 + d_stack * cos(alpha)) / sin(alpha)", "bas de la carte, le long de la pente"),
    ("s_c", "=s0 + pcb_h / 2", "centre du PCB, le long de la pente"),
    ("flip", "=cos(disco_rot)", "1 ou -1"),
    ("bay_board", "=pcb_w + conn_over + 2 * play", "largeur de la baie carte (à droite)"),
    ("larg", "=2 * joue + bay_spk + bay_board", "largeur hors tout"),
    ("x_b0", "=joue + bay_spk", "début de la baie carte"),
    ("x_c", "=x_b0 + play + pcb_w / 2 + conn_over * (1 - flip) / 2", "centre du PCB en X"),
    ("win_s", "=s_c + flip * act_dy", "centre de la zone active, le long de la pente"),
    ("win_xc", "=x_c + flip * act_dx", "centre de la zone active en X"),
    ("spk_x", "=joue + bay_spk / 2", "axe du HP"),
    ("spk_s", "=win_s", "HP aligné sur l'écran"),
    ("ls_min", "=max(s0 + pcb_h + edge_margin; spk_s + spk_frame / 2 + 6)", "longueur de façade minimale (face extérieure)"),
    ("haut", "=ceil(ls_min * sin(alpha) + t_fr4)", "hauteur hors tout (le dessus coiffe la façade)"),
    ("ls", "=haut / sin(alpha)", "ligne de pente : arête avant -> face supérieure du dessus"),
    ("z_in", "=haut - t_fr4", "dessous du dessus"),
    ("s_nose", "=t_fr4 * (1 + cos(alpha)) / sin(alpha)", "début de la façade : son coin intérieur bas est posé sur le fond"),
    ("ls_f", "=z_in / sin(alpha)", "fin de la façade : son coin extérieur haut touche le dessous du dessus"),
    ("y_f0", "=s_nose * cos(alpha)", "arête avant du fond (sous le coin extérieur bas de la façade)"),
    ("y_cap", "=z_in / tan(alpha)", "arête avant du dessus (sur le coin extérieur haut de la façade)"),
    ("y_top", "=haut / tan(alpha)", "ligne de pente à la hauteur du dessus (lèvre du chapeau : y_top - y_cap)"),
    ("mag_back", "=spk_s * cos(alpha) + (t_fr4 + spk_depth) * sin(alpha) + spk_mag / 2 * cos(alpha)", "point le plus en arrière de l'aimant, en Y"),
    ("mag_yc", "=spk_s * cos(alpha) + (t_fr4 + spk_depth) * sin(alpha)", "centre de la face arrière de l'aimant (Y, Z)"),
    ("mag_zc", "=spk_s * sin(alpha) - (t_fr4 + spk_depth) * cos(alpha)", ""),
    ("carte_ztop", "=t_fr4 + carte_standoff + carte_t + irm20_h", "haut de l'IRM-20 sur sa carte"),
    ("carte_y0", "=mag_yc + (carte_ztop - mag_zc) / tan(alpha) + 1 - (carte_d - 1.5 - irm20_w)", "carte d'alim derrière l'aimant : IRM-20 à 1 mm du plan arrière de l'aimant"),
    ("y_stack_irm", "=((t_fr4 + irm30_h + d_stack * cos(alpha)) / sin(alpha)) * cos(alpha) + d_stack * sin(alpha)", "dos de la carte à la hauteur de l'IRM-30"),
    ("irm_y0", "=y_stack_irm + 1", "face avant de l'IRM-30"),
    ("amp_y0", "=((t_fr4 + amp_h + d_stack * cos(alpha)) / sin(alpha)) * cos(alpha) + d_stack * sin(alpha) + 1", "ampli sous la carte, derrière l'empilement"),
    ("prof", "=ceil(max(mag_back + 4; irm_y0 + irm30_w + 1; carte_y0 + carte_d + 1) + t_fr4)", "profondeur hors tout"),
    ("y_bf", "=t_fr4 * (1 + cos(alpha)) / sin(alpha)", "coin intérieur avant du fond (= s_nose)"),
    ("ys_top", "=((haut - t_fr4 + t_fr4 * cos(alpha)) / sin(alpha)) * cos(alpha) + t_fr4 * sin(alpha)", "coin intérieur avant du dessus"),
    ("win_x0", "=x_c + min(flip * glass_x0; flip * glass_x1) - win_clear", "fenêtre"),
    ("win_x1", "=x_c + max(flip * glass_x0; flip * glass_x1) + win_clear", ""),
    ("win_s0", "=s_c + min(flip * glass_z0; flip * glass_z1) - win_clear", ""),
    ("win_s1", "=s_c + max(flip * glass_z0; flip * glass_z1) + win_clear", ""),
    ("cadre_s0", "=s_c + min(flip * pcb66_z0; flip * pcb66_z1)", "barrettes : étendue du PCB écran"),
    ("cadre_s1", "=s_c + max(flip * pcb66_z0; flip * pcb66_z1)", ""),
    ("vis_s1", "=s_c + flip * screw_z1", "vis d'écran, le long de la pente"),
    ("vis_s2", "=s_c + flip * screw_z2", ""),
    ("btn_x", "=x_c + flip * btn_bx", "poussoir"),
    ("btn_s", "=s_c + flip * btn_bz", ""),
    ("gap_cap", "=glass_to_pcb - btn_cap - t_fr4", "face intérieure de la façade -> capuchon"),
    ("plunger_hole", "=plunger_d + 0.4", ""),
    ("spk_hole_r", "=spk_hole_diag / 2 / sqrt(2)", "trous HP : (±r, ±r)"),
    ("irm30_x", "=x_b0 + bay_board - 2 - irm30_l", "IRM-30 couché contre le dos, à droite de la baie carte"),
    ("irm30_y", "=prof - t_fr4 - 1 - irm30_w", ""),
    ("amp_x", "=x_b0 + 1.5", "ampli au sol, à gauche de la baie carte"),
    ("carte_x", "=joue + (bay_spk - carte_w) / 2", "carte d'alim au sol, baie HP, derrière l'aimant"),
    ("sma_y", "=prof - t_fr4 - sma_back", ""), ("sma_z", "=t_fr4 + sma_up", ""),
    ("c8_y", "=prof - t_fr4 - c8_back", ""), ("c8_z", "=t_fr4 + c8_up", ""),
]


def out_dir():
    if os.environ.get("RADIO_OUT"):
        return os.environ["RADIO_OUT"]
    try:
        return os.path.dirname(os.path.abspath(__file__))
    except NameError:
        return os.getcwd()


# ---------------------------------------------------------------------------
# Aides Sketcher / PartDesign
# ---------------------------------------------------------------------------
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


# ---------------------------------------------------------------------------
# Construction
# ---------------------------------------------------------------------------
def make_params(doc):
    ss = doc.addObject("Spreadsheet::Sheet", "Params")
    ss.set("A1", "Paramètre"); ss.set("B1", "Valeur"); ss.set("C1", "Commentaire")
    row = 2
    for alias, value, comment in PARAMS:
        ss.set("A%d" % row, alias)
        if value is not None:
            ss.set("B%d" % row, value)
            ss.setAlias("B%d" % row, alias)
            ss.set("C%d" % row, comment)
        row += 1
    ss.setColumnWidth("A", 160); ss.setColumnWidth("C", 360)
    doc.recompute()
    return ss


def joue_screws(p, which):
    """Positions (le long du panneau, expression) des vis panneau -> joue."""
    if which == "facade":
        return ((20, "20"), (p["ls"] / 2, "Params.ls / 2"), (p["ls"] - 20, "Params.ls - 20"))
    if which == "fond":
        return ((p["y_bf"] + 15, "Params.y_bf + 15"), (p["prof"] - p["t_fr4"] - 15, "Params.prof - Params.t_fr4 - 15"))
    if which == "dessus":
        return ((p["ys_top"] + 10, "Params.ys_top + 10"), (p["prof"] - p["t_fr4"] - 10, "Params.prof - Params.t_fr4 - 10"))
    if which == "dos":
        return ((15, "15"), (p["z_in"] - 12, "Params.z_in - 12"))


def joue_x(p):
    return ((p["joue"] / 2, "Params.joue / 2"), (p["larg"] - p["joue"] / 2, "Params.larg - Params.joue / 2"))


def build_facade(doc, p):
    body = doc.addObject("PartDesign::Body", "Facade")
    p_pente = plane(body, "Plan_pente", V(0, 0, 0), p["alpha"], {"Rotation.Angle": "Params.alpha"})
    t = p["t_fr4"]

    s = Sk(body, "Esq_Facade", p_pente)
    s.rect(0, p["s_nose"], p["larg"], p["ls_f"] - p["s_nose"], None, "Params.s_nose", "Params.larg", "Params.ls_f - Params.s_nose")
    pad(body, "Plaque_facade", s.sk, t, "Params.t_fr4", reversed_=True)

    # Fenêtre = verre + jeu, coupe droite.
    s = Sk(body, "Esq_Fenetre", p_pente)
    s.rect2(p["win_x0"], p["win_s0"], p["win_x1"], p["win_s1"], "Params.win_x0", "Params.win_s0", "Params.win_x1", "Params.win_s1")
    pocket(body, "Fenetre", s.sk, t + 1, "Params.t_fr4 + 1")

    # 4 vis de l'écran, de part et d'autre du verre.
    s = Sk(body, "Esq_Vis_ecran", p_pente)
    for sx, ex_x in ((p["x_c"] - p["screw_dx"], "Params.x_c - Params.screw_dx"), (p["x_c"] + p["screw_dx"], "Params.x_c + Params.screw_dx")):
        for sz, ex_z in ((p["vis_s1"], "Params.vis_s1"), (p["vis_s2"], "Params.vis_s2")):
            s.circle(sx, sz, p["screw_hole"], "Params.screw_hole", ex_x, ex_z)
    pocket(body, "Vis_ecran", s.sk, t + 1, "Params.t_fr4 + 1")

    # Grille du HP : trou central + couronnes de 6k trous, tant qu'elles tiennent dans spk_cut.
    at = App.Placement(V(p["spk_x"], p["spk_s"], 0), App.Rotation())
    at_ex = {"Base.x": "Params.spk_x", "Base.y": "Params.spk_s"}
    k = 0
    while k * p["grille_pitch"] + p["grille_hole"] / 2 <= p["spk_cut"] / 2:
        s = Sk(body, "Esq_HP_couronne%d" % k, p_pente, at, at_ex)
        if k == 0:
            gc = s.sk.addGeometry(Part.Circle(V(0, 0, 0), V(0, 0, 1), p["grille_hole"] / 2))
            s.dim("Diameter", (gc,), p["grille_hole"], "Params.grille_hole")
            s.c("Coincident", gc, 3, -1, 1)
        else:
            s.circle(k * p["grille_pitch"], 0, p["grille_hole"], "Params.grille_hole", "%d * Params.grille_pitch" % k, None)
        pk = pocket(body, "HP_trous%d" % k, s.sk, t + 1, "Params.t_fr4 + 1")
        if k:
            polar(body, "HP_couronne%d" % k, pk, s.sk, 6 * k)
        k += 1
    # 4 vis du HP, sur la diagonale du cadre.
    s = Sk(body, "Esq_HP_vis", p_pente, at, at_ex)
    s.circle(p["spk_hole_r"], p["spk_hole_r"], p["spk_screw"], "Params.spk_screw", "Params.spk_hole_r", "Params.spk_hole_r")
    pk = pocket(body, "HP_vis_trou", s.sk, t + 1, "Params.t_fr4 + 1")
    polar(body, "HP_vis", pk, s.sk, 4)

    # Poussoir du bouton bleu.
    s = Sk(body, "Esq_Poussoir", p_pente)
    s.circle(p["btn_x"], p["btn_s"], p["plunger_hole"], "Params.plunger_hole", "Params.btn_x", "Params.btn_s")
    pocket(body, "Poussoir", s.sk, t + 1, "Params.t_fr4 + 1")

    # Vis vers les joues : 3 par côté.
    s = Sk(body, "Esq_Vis_joues_facade", p_pente)
    for jx, ex_x in joue_x(p):
        for js, ex_s in joue_screws(p, "facade"):
            s.circle(jx, js, p["vis_joue"], "Params.vis_joue", ex_x, ex_s)
    pocket(body, "Vis_joues_facade", s.sk, t + 1, "Params.t_fr4 + 1")
    return body, p_pente


def build_flat_panel(doc, p, name, support_kind, rect_args, screws):
    """Panneau plat : fond (plan XY), dessus (XY décalé), dos (plan vertical en Y = prof)."""
    body = doc.addObject("PartDesign::Body", name)
    if support_kind == "fond":
        sup = origin(body, "XY_Plane"); off = None; off_ex = None; rev = False
    elif support_kind == "dessus":
        sup = origin(body, "XY_Plane"); off = App.Placement(V(0, 0, p["z_in"]), App.Rotation()); off_ex = {"Base.z": "Params.z_in"}; rev = False
    else:  # dos : plan XY tourné de 90° autour de X, en Y = prof ; sa normale rentre dans la boîte
        sup = plane(body, "Plan_dos", V(0, p["prof"], 0), 90, {"Base.y": "Params.prof"}); off = None; off_ex = None; rev = False
    s = Sk(body, "Esq_" + name, sup, off, off_ex)
    s.rect(*rect_args)
    pad(body, "Plaque_" + name, s.sk, p["t_fr4"], "Params.t_fr4", reversed_=rev)
    s = Sk(body, "Esq_Vis_joues_" + name, sup, off, off_ex)
    for jx, ex_x in joue_x(p):
        for js, ex_s in screws:
            s.circle(jx, js, p["vis_joue"], "Params.vis_joue", ex_x, ex_s)
    pocket(body, "Vis_joues_" + name, s.sk, through=True)
    return body


def fond_fixations(doc, body, p):
    """Trous du fond pour les pattes de l'IRM-30 (4 x Ø3,4) et les entretoises de la carte d'alim (4 x Ø3,2)."""
    sup = origin(body, "XY_Plane")
    s = Sk(body, "Esq_Fix_IRM30", sup)
    for ex_x in ("Params.irm30_x + Params.irm30_hole_x", "Params.irm30_x + Params.irm30_l - Params.irm30_hole_x"):
        for ex_y in ("Params.irm30_y + Params.irm30_w / 2 - Params.irm30_hole_dy", "Params.irm30_y + Params.irm30_w / 2 + Params.irm30_hole_dy"):
            s.circle(eval_expr(p, ex_x), eval_expr(p, ex_y), p["irm30_hole"], "Params.irm30_hole", ex_x, ex_y)
    pocket(body, "Fix_IRM30", s.sk, through=True)
    s = Sk(body, "Esq_Fix_carte_alim", sup)
    for ex_x in ("Params.carte_x + Params.carte_hole_in", "Params.carte_x + Params.carte_w - Params.carte_hole_in"):
        for ex_y in ("Params.carte_y0 + Params.carte_hole_in", "Params.carte_y0 + Params.carte_d - Params.carte_hole_in"):
            s.circle(eval_expr(p, ex_x), eval_expr(p, ex_y), p["carte_hole"], "Params.carte_hole", ex_x, ex_y)
    pocket(body, "Fix_carte_alim", s.sk, through=True)


def eval_expr(p, expr):
    """Valeur numérique d'une expression arithmétique « Params.a + Params.b / 2 - 3 » (géométrie initiale avant liaison)."""
    import re
    return float(eval(re.sub(r"Params\.(\w+)", lambda m: repr(p[m.group(1)]), expr), {"__builtins__": {}}, {}))


def build_cadre(doc, p, p_pente_owner):
    """Deux barrettes FR4 de 1,6 mm entre la façade et le PCB de l'écran, percées pour les vis."""
    body = doc.addObject("PartDesign::Body", "Barrettes")
    p_pente = plane(body, "Plan_pente_barrettes", V(0, 0, 0), p["alpha"], {"Rotation.Angle": "Params.alpha"})
    off = App.Placement(V(0, 0, -p["t_fr4"]), App.Rotation()); off_ex = {"Base.z": "-Params.t_fr4"}
    s = Sk(body, "Esq_Barrettes", p_pente, off, off_ex)
    s.rect2(p["x_c"] - p["pcb_w"] / 2, p["cadre_s0"], p["win_x0"], p["cadre_s1"],
            "Params.x_c - Params.pcb_w / 2", "Params.cadre_s0", "Params.win_x0", "Params.cadre_s1")
    s.rect2(p["win_x1"], p["cadre_s0"], p["x_c"] + p["pcb_w"] / 2, p["cadre_s1"],
            "Params.win_x1", "Params.cadre_s0", "Params.x_c + Params.pcb_w / 2", "Params.cadre_s1")
    pad(body, "Plaque_barrettes", s.sk, p["t_cadre"], "Params.t_cadre", reversed_=True)
    s = Sk(body, "Esq_Vis_barrettes", p_pente, off, off_ex)
    for sx, ex_x in ((p["x_c"] - p["screw_dx"], "Params.x_c - Params.screw_dx"), (p["x_c"] + p["screw_dx"], "Params.x_c + Params.screw_dx")):
        for sz, ex_z in ((p["vis_s1"], "Params.vis_s1"), (p["vis_s2"], "Params.vis_s2")):
            s.circle(sx, sz, p["screw_hole"], "Params.screw_hole", ex_x, ex_z)
    pocket(body, "Vis_barrettes", s.sk, through=True)
    return body


def build_joue(doc, p, side):
    """Joue = bouchon au contour intérieur du tube, extrudée sur son épaisseur."""
    body = doc.addObject("PartDesign::Body", "Joue_" + side)
    yz = origin(body, "YZ_Plane")
    x0 = 0 if side == "G" else p["larg"] - p["joue"]
    ex_x0 = "0" if side == "G" else "Params.larg - Params.joue"
    off = App.Placement(V(0, 0, x0), App.Rotation()); off_ex = {"Base.z": ex_x0}
    s = Sk(body, "Esq_Joue_" + side, yz, off, off_ex)
    t = p["t_fr4"]
    pts = [(p["y_bf"], t), (p["prof"] - t, t), (p["prof"] - t, p["z_in"]), (p["ys_top"], p["z_in"])]
    ex = [("Params.y_bf", "Params.t_fr4"), ("Params.prof - Params.t_fr4", "Params.t_fr4"),
          ("Params.prof - Params.t_fr4", "Params.z_in"), ("Params.ys_top", "Params.z_in")]
    s.polygon(pts, ex)
    pad(body, "Bloc_" + side, s.sk, p["joue"], "Params.joue")

    if side == "G":
        # SMA : perçage traversant depuis l'extérieur, lamage depuis l'intérieur.
        s = Sk(body, "Esq_SMA", yz, off, off_ex)
        s.circle(p["sma_y"], p["sma_z"], p["sma_hole"], "Params.sma_hole", "Params.sma_y", "Params.sma_z")
        pocket(body, "SMA", s.sk, through=True)
        off_in = App.Placement(V(0, 0, p["joue"]), App.Rotation()); off_in_ex = {"Base.z": "Params.joue"}
        s = Sk(body, "Esq_Lamage_SMA", yz, off_in, off_in_ex)
        s.circle(p["sma_y"], p["sma_z"], p["cbore_d"], "Params.cbore_d", "Params.sma_y", "Params.sma_z")
        pocket(body, "Lamage_SMA", s.sk, p["joue"] - p["side_wall"], "Params.joue - Params.side_wall")
    else:
        # C8 : découpe rectangulaire + 2 trous de vis, traversants.
        s = Sk(body, "Esq_C8", yz, off, off_ex)
        s.rect(p["c8_y"] - p["c8_cut_w"] / 2, p["c8_z"] - p["c8_cut_h"] / 2, p["c8_cut_w"], p["c8_cut_h"],
               "Params.c8_y - Params.c8_cut_w / 2", "Params.c8_z - Params.c8_cut_h / 2", "Params.c8_cut_w", "Params.c8_cut_h")
        for dy, ex_dy in ((-p["c8_pitch"] / 2, "Params.c8_y - Params.c8_pitch / 2"), (p["c8_pitch"] / 2, "Params.c8_y + Params.c8_pitch / 2")):
            s.circle(p["c8_y"] + dy, p["c8_z"], 3, "3", ex_dy, "Params.c8_z")
        pocket(body, "Decoupe_C8", s.sk, through=True)
    return body


# ---------------------------------------------------------------------------
# Composants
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


def build_carte_alim(doc, part, p):
    """Carte d'alim (FR4 1,6 sur 4 entretoises) : bornier 230 V entrée, bornier 230 V vers l'IRM-30,
    IRM-20-5 à picots, bornier 5 V vers la carte (CN14). Le fusible est volant sur le câble secteur.
    Origine : coin avant-gauche de la carte, au sol."""
    Wc, Dc, tc, so = p["carte_w"], p["carte_d"], p["carte_t"], p["carte_standoff"]
    hi = p["carte_hole_in"]
    green, nylon, black = (0.1, 0.38, 0.2), (0.9, 0.9, 0.85), (0.1, 0.1, 0.1)
    pcb = Part.makeBox(Wc, Dc, tc, V(0, 0, so))
    for ex in (hi, Wc - hi):
        for ey in (hi, Dc - hi):
            pcb = pcb.cut(Part.makeCylinder(p["carte_hole"] / 2, tc + 2, V(ex, ey, so - 1)))
            feat(doc, part, "Entretoise_%.0f_%.0f" % (ex, ey), Part.makeCylinder(2.5, so, V(ex, ey, 0)), nylon)
    feat(doc, part, "Carte_alim_PCB", pcb, green)
    z = so + tc
    bw, bd, bh = p["bornier_w"], p["bornier_d"], p["bornier_h"]
    terminal_block(doc, part, "Bornier_230V_in", 1.5, 1.5, z, bw, bd, bh, (0.25, 0.3, 0.65))
    terminal_block(doc, part, "Bornier_230V_IRM30", 1.5 + bw + 1.5, 1.5, z, bw, bd, bh, (0.25, 0.3, 0.65))
    # IRM-20-5 : corps 52,4 x 27,2 x 24, picots Ø1 x 3,5 (AC/N, AC/L côté x = 3,4 ; -V, +V côté x = 48,4).
    ix, iy = 2 * (1.5 + bw) + 1.5, Dc - 1.5 - p["irm20_w"]
    feat(doc, part, "IRM20_corps", rounded_box(p["irm20_l"], p["irm20_w"], p["irm20_h"], 1.5, V(ix, iy, z)), black)
    for name, (px, py) in (("AC_N", (3.4, 3.2)), ("AC_L", (3.4, 24)), ("V_moins", (48.4, 3.2)), ("V_plus", (48.4, 11.2))):
        feat(doc, part, "IRM20_picot_" + name, Part.makeCylinder(0.5, p["irm20_pin"] + tc, V(ix + px, iy + py, so - p["irm20_pin"] + 0.5)), (0.75, 0.75, 0.78))
    terminal_block(doc, part, "Bornier_5V_out", Wc - 1.5 - bw, 1.5, z, bw, bd, bh)


def build_ampli(doc, part, p):
    """Module TPA3118 PBTL : PCB bleu, puce + self, 2 borniers (alimentation, HP). Origine : coin avant-gauche, au sol."""
    W, D, H = p["amp_w"], p["amp_d"], p["amp_h"]
    feat(doc, part, "Ampli_PCB", Part.makeBox(W, D, 1.6), (0.15, 0.3, 0.55))
    feat(doc, part, "Ampli_composants", Part.makeBox(W - 10, D - 18, H - 1.6 - 2, V(5, 9, 1.6)), (0.2, 0.2, 0.22))
    terminal_block(doc, part, "Ampli_bornier_alim", 3, D - 8, 1.6, 10, 7.5, H - 1.6)
    terminal_block(doc, part, "Ampli_bornier_HP", W - 13, D - 8, 1.6, 10, 7.5, H - 1.6)


def build_disco_simple(doc, part):
    green, black, grey = (0.10, 0.35, 0.15), (0.12, 0.12, 0.12), (0.35, 0.35, 0.35)
    t = 1.5748
    prim(doc, part, "Box", "MB1248_PCB", at(-63.5, 0, -44), green, Length=127, Width=t, Height=88)
    prim(doc, part, "Box", "MB1248_composants_dos", at(-60, t, -41), grey, Length=120, Width=10.5748 - t, Height=82)
    prim(doc, part, "Box", "MB1166_PCB", at(-63.5, -9.5748, -44), green, Length=127, Width=t, Height=59.74)
    prim(doc, part, "Box", "MB1166_verre", at(-53.93, -13.1748, -44), black, Length=106.66, Width=3.6, Height=59.73)
    prim(doc, part, "Box", "Bouton_B1", at(35.8, -10.06, 33), (0.1, 0.3, 0.8), Length=6, Width=10.06, Height=6)


def build_components(doc, p):
    g = doc.addObject("App::DocumentObjectGroup", "Composants")
    pente = container(doc, None, "Repere_pente", at(0, 0, 0, V(1, 0, 0), 55), {"Rotation.Angle": "Params.alpha"})
    g.addObject(pente)
    rot = container(doc, pente, "Disco", at(0, 0, 0),
                    {"Base.x": "Params.x_c", "Base.y": "Params.s_c", "Rotation.Angle": "Params.disco_rot"})
    disco = container(doc, rot, "Disco_carte", at(0, 0, 0, V(1, 0, 0), -90), {"Base.z": "-Params.glass_to_pcb"})
    step = os.path.join(out_dir(), DISCO_STEP)
    if os.path.exists(step):
        import Import
        before = set(doc.Objects)
        Import.insert(step, doc.Name)
        new = set(doc.Objects) - before
        for o in new:
            if not o.InList:
                disco.addObject(o)
        colors = (("MB1248", (0.10, 0.35, 0.15)), ("MB1166", (0.12, 0.12, 0.14)), ("Entretoise", (0.8, 0.7, 0.3)))
        for o in list(new):
            if o.TypeId != "Part::Feature":
                continue
            if o.Label.startswith("Vis"):          # remplacées par des vis plus longues, sur la façade
                doc.removeObject(o.Name)
                continue
            for key, col in colors:
                if o.Label.startswith(key):
                    o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = col
    else:
        build_disco_simple(doc, disco)

    # Vis de l'écran (cosmétiques) : tête Ø8 x 3 sur la façade, tige Ø4 jusqu'aux entretoises.
    metal = (0.7, 0.7, 0.72)
    vis = container(doc, pente, "Vis_ecran_longues", at(0, 0, 0), {})
    for i, (sx, ex_x) in enumerate((("-", "Params.x_c - Params.screw_dx"), ("+", "Params.x_c + Params.screw_dx"))):
        for j, ex_s in enumerate(("Params.vis_s1", "Params.vis_s2")):
            o = prim(doc, vis, "Cylinder", "Vis_tete%d" % (2 * i + j), at(0, 0, 0), metal, Radius=4, Height=3)
            o.setExpression(".Placement.Base.x", ex_x); o.setExpression(".Placement.Base.y", ex_s)
            o = prim(doc, vis, "Cylinder", "Vis_tige%d" % (2 * i + j), at(0, 0, 0), metal, Radius=2,
                     Height="Params.t_fr4 + Params.t_cadre + Params.pcb_t + 8")
            o.setExpression(".Placement.Base.x", ex_x); o.setExpression(".Placement.Base.y", ex_s)
            o.setExpression(".Placement.Base.z", "-(Params.t_fr4 + Params.t_cadre + Params.pcb_t + 8)")

    # Haut-parleur FRS 8 derrière la façade (z = 0 sur la face intérieure de la façade, z < 0 vers l'intérieur).
    hp = container(doc, pente, "HP", at(0, 0, 0), {"Base.x": "Params.spk_x", "Base.y": "Params.spk_s", "Base.z": "-Params.t_fr4"})
    build_speaker(doc, hp, p)

    # Poussoir : tige guidée par la façade, collerette mince sous la façade (1,1 mm de place).
    btn = container(doc, pente, "Poussoir_bouton", at(0, 0, 0), {"Base.x": "Params.btn_x", "Base.y": "Params.btn_s"})
    brass = (0.75, 0.6, 0.3)
    o = prim(doc, btn, "Cylinder", "Poussoir_tige", at(0, 0, 0), brass, Radius="Params.plunger_d / 2",
             Height="Params.t_fr4 + Params.gap_cap - 0.3 + Params.plunger_proud")
    o.setExpression(".Placement.Base.z", "-Params.t_fr4 - Params.gap_cap + 0.3")
    o = prim(doc, btn, "Cylinder", "Poussoir_collerette", at(0, 0, 0), brass, Radius="Params.plunger_collar / 2", Height="Params.plunger_collar_t")
    o.setExpression(".Placement.Base.z", "-Params.t_fr4 - Params.plunger_collar_t")

    # Au sol : IRM-30 couché (baie carte, à droite), ampli (baie carte, à gauche, sous la carte),
    # carte d'alim derrière l'aimant du HP et dongle sous le HP (baie HP).
    fond = container(doc, None, "Fond_composants", at(0, 0, 0), {})
    g.addObject(fond)
    irm30 = container(doc, fond, "IRM_30_12ST", at(0, 0, 0), {"Base.x": "Params.irm30_x", "Base.y": "Params.irm30_y", "Base.z": "Params.t_fr4"})
    build_irm30(doc, irm30, p)
    carte = container(doc, fond, "Carte_alim", at(0, 0, 0), {"Base.x": "Params.carte_x", "Base.y": "Params.carte_y0", "Base.z": "Params.t_fr4"})
    build_carte_alim(doc, carte, p)
    amp = container(doc, fond, "Ampli_TPA3118", at(0, 0, 0), {"Base.x": "Params.amp_x", "Base.y": "Params.amp_y0", "Base.z": "Params.t_fr4"})
    build_ampli(doc, amp, p)
    box_at(doc, fond, "Dongle_C100", (0.1, 0.1, 0.1), "Params.joue + 10", "14", "Params.t_fr4",
           "Params.dongle_w", "Params.dongle_d", "Params.dongle_h")

    # Embases : C8 à droite (traverse la joue), SMA à gauche.
    c8 = container(doc, None, "Embase_C8", at(0, 0, 0), {})
    g.addObject(c8)
    # Bride à l'extérieur de la joue, corps dans la découpe, cosses à l'intérieur.
    box_at(doc, c8, "C8_bride", (0.1, 0.1, 0.1), "Params.larg", "Params.c8_y - Params.c8_body_w / 2",
           "Params.c8_z - Params.c8_body_h / 2", "2", "Params.c8_body_w", "Params.c8_body_h")
    box_at(doc, c8, "C8_corps", (0.1, 0.1, 0.1), "Params.larg - Params.joue", "Params.c8_y - Params.c8_cut_w / 2 + 0.3",
           "Params.c8_z - Params.c8_cut_h / 2 + 0.3", "Params.joue", "Params.c8_cut_w - 0.6", "Params.c8_cut_h - 0.6")
    box_at(doc, c8, "C8_cosses", (0.6, 0.6, 0.62), "Params.larg - Params.joue - Params.c8_body_in", "Params.c8_y - 8",
           "Params.c8_z - 5", "Params.c8_body_in", "16", "10")
    sma = container(doc, None, "SMA_antenne", at(0, 0, 0, V(0, 1, 0), -90), {"Base.x": "0", "Base.y": "Params.sma_y", "Base.z": "Params.sma_z"})
    g.addObject(sma)
    gold = (0.85, 0.7, 0.3)
    o = prim(doc, sma, "Cylinder", "SMA_corps", at(0, 0, 0), gold, Radius=3.2, Height="Params.side_wall + 9")
    o.setExpression(".Placement.Base.z", "-Params.side_wall - 3")
    prim(doc, sma, "Prism", "SMA_ecrou_ext", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o = prim(doc, sma, "Prism", "SMA_ecrou_int", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o.setExpression(".Placement.Base.z", "-Params.side_wall - 2")
    return g


# ---------------------------------------------------------------------------
# Contrôles, exports, aperçus
# ---------------------------------------------------------------------------
def global_solids(group):
    out = {}

    def walk(o, key):
        if o.TypeId in ("App::Part", "App::DocumentObjectGroup"):
            for c in o.Group:
                walk(c, key or (None if o.Name in ("Composants", "Repere_pente", "Fond_composants") else o.Name))
        elif hasattr(o, "Shape") and not o.Shape.isNull() and o.Shape.Volume > 0:
            s = o.Shape.copy()
            s.Placement = o.getGlobalPlacement()
            out[o.Name] = (s, tuple(getattr(o, "Couleur", (0.5, 0.5, 0.5))[:3]), key or o.Name)
    walk(group, None)
    return out


def check(bodies, comps):
    msgs = []
    cross = ("Poussoir_bouton", "SMA_antenne", "Embase_C8", "Vis_ecran_longues")   # traversent volontairement une paroi
    for name, (s, _, key) in comps.items():
        if key in cross:
            continue
        for body in bodies:
            v = s.common(body.Shape).Volume
            if v > 0.5:
                msgs.append("COLLISION %s / %s : %.0f mm3" % (name, body.Name, v))
    items = [(n, v) for n, v in comps.items() if v[2] != "Vis_ecran_longues"]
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


def render(path, parts, box_, elev, azim, title):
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
            while stack:
                t = stack.pop()
                if max(np.linalg.norm(t[i] - t[i - 1]) for i in range(3)) > 12:
                    m01, m12, m20 = (t[0] + t[1]) / 2, (t[1] + t[2]) / 2, (t[2] + t[0]) / 2
                    stack += [np.array(q) for q in ((t[0], m01, m20), (m01, t[1], m12), (m20, m12, t[2]), (m01, m12, m20))]
                else:
                    tris.append(t); cols.append(col)
    fig = plt.figure(figsize=(11, 8), dpi=110)
    ax = fig.add_subplot(projection="3d")
    ax.add_collection3d(Poly3DCollection(tris, facecolors=cols, edgecolors="none"))
    ax.set_xlim(0, W); ax.set_ylim(-40, D + 40); ax.set_zlim(0, H)
    ax.set_box_aspect((W, D + 80, H))
    ax.view_init(elev=elev, azim=azim)
    ax.set_axis_off(); ax.set_title(title)
    fig.savefig(path, bbox_inches="tight"); plt.close(fig)


def render_sections(path, items, cuts):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, axes = plt.subplots(1, len(cuts), figsize=(6.5 * len(cuts), 6.5), dpi=110)
    for ax, (title, x) in zip(axes, cuts):
        for shape, color in items:
            for w in shape.slice(V(1, 0, 0), x):
                for e in w.Edges:
                    q = e.discretize(Deflection=0.05)
                    ax.plot([pt.y for pt in q], [pt.z for pt in q], color=color, lw=1.6)
        ax.set_aspect("equal"); ax.grid(alpha=0.3)
        ax.set_xlabel("Y profondeur (mm)"); ax.set_ylabel("Z hauteur (mm)")
        ax.set_title("%s, X = %.1f mm" % (title, x))
    fig.savefig(path, bbox_inches="tight"); plt.close(fig)


def export(doc, p, bodies, comps):
    import Import
    d = out_dir()
    doc.saveAs(os.path.join(d, "radio_reveil_hybride.FCStd"))
    parts = list(bodies) + [o for o in doc.Objects if o.TypeId.startswith("Part::")]
    Import.export(parts, os.path.join(d, "radio_reveil_hybride.step"))

    B = {b.Name: b for b in bodies}
    # Joues : contour + perçages, vues depuis l'extérieur de chaque joue (repère Y, Z).
    jg = sketch_segments(doc.getObject("Esq_Joue_G")) + sketch_segments(doc.getObject("Esq_SMA")) + sketch_segments(doc.getObject("Esq_Lamage_SMA"))
    jd = sketch_segments(doc.getObject("Esq_Joue_D")) + sketch_segments(doc.getObject("Esq_C8"))
    write_dxf(os.path.join(d, "gabarits_joues.dxf"), [jg, jd], p["prof"] + 30, ["joue_gauche", "joue_droite"])
    # Panneaux FR4 : contours extérieurs avec tous les perçages, pour KiCad (Edge.Cuts).
    panels = [("facade", B["Facade"], doc.getObject("Plan_pente")),
              ("fond", B["Fond"], origin(B["Fond"], "XY_Plane")),
              ("dessus", B["Dessus"], origin(B["Dessus"], "XY_Plane")),
              ("dos", B["Dos"], doc.getObject("Plan_dos")),
              ("barrettes", B["Barrettes"], doc.getObject("Plan_pente_barrettes"))]
    write_dxf(os.path.join(d, "panneaux_fr4.dxf"), [face_outline(b, pl) for _, b, pl in panels],
              p["larg"] + 30, [n for n, _, _ in panels])

    W, D, H = p["larg"], p["prof"], p["haut"]
    fr4, wood = (0.12, 0.14, 0.12), (0.80, 0.62, 0.38)
    shells = [(B[n].Shape, fr4) for n in ("Facade", "Fond", "Dessus", "Dos")] + [(B["Barrettes"].Shape, (0.35, 0.4, 0.2))]
    joues = [(B["Joue_G"].Shape, wood), (B["Joue_D"].Shape, wood)]
    others = [(sh, c) for sh, c, _ in comps.values()]
    box_ = (W, D, H)
    render(os.path.join(d, "hybride_vue_face.png"), shells + joues + others, box_, 22, -120, "Vue de face")
    render(os.path.join(d, "hybride_ecorche.png"),
           [(B[n].Shape, fr4) for n in ("Fond", "Dos")] + [(B["Joue_G"].Shape, wood)] + others, box_, 28, 40,
           "Écorché : façade, dessus et joue droite retirés")
    render_sections(os.path.join(d, "hybride_coupes.png"),
                    shells + joues + others,
                    [("Coupe HP", p["spk_x"]), ("Coupe écran", p["win_xc"]), ("Coupe poussoir", p["btn_x"])])


def build():
    if DOC_NAME in App.listDocuments():
        App.closeDocument(DOC_NAME)
    doc = App.newDocument(DOC_NAME)
    ss = make_params(doc)
    p = {alias: float(ss.get(alias)) for alias, value, _ in PARAMS if value is not None}
    facade, p_pente = build_facade(doc, p)
    t = p["t_fr4"]
    # Le fond passe sous la façade et le dos, le dessus (le « chapeau ») coiffe la façade et le dos :
    # toutes les coupes sont droites (JLC), le dos reste une trappe glissée entre fond et dessus.
    fond = build_flat_panel(doc, p, "Fond", "fond",
                            (0, p["y_f0"], p["larg"], p["prof"] - p["y_f0"], None, "Params.y_f0", "Params.larg", "Params.prof - Params.y_f0"),
                            joue_screws(p, "fond"))
    fond_fixations(doc, fond, p)
    dessus = build_flat_panel(doc, p, "Dessus", "dessus",
                              (0, p["y_cap"], p["larg"], p["prof"] - p["y_cap"], None, "Params.y_cap", "Params.larg", "Params.prof - Params.y_cap"),
                              joue_screws(p, "dessus"))
    dos = build_flat_panel(doc, p, "Dos", "dos",
                           (0, t, p["larg"], p["z_in"] - t, None, "Params.t_fr4", "Params.larg", "Params.z_in - Params.t_fr4"),
                           joue_screws(p, "dos"))
    cadre = build_cadre(doc, p, p_pente)
    jg = build_joue(doc, p, "G")
    jd = build_joue(doc, p, "D")
    build_components(doc, p)
    doc.recompute()

    bodies = [facade, fond, dessus, dos, cadre, jg, jd]
    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    comps = global_solids(doc.getObject("Composants"))
    inner = (p["larg"] - 2 * p["joue"]) * ((p["prof"] - 2 * t) * (p["haut"] - 2 * t) - 0.5 * (p["ys_top"] - p["y_bf"]) * (p["haut"] - 2 * t))
    report = [
        "Boîtier : L %.1f x P %.0f x H %.0f mm, pente %.0f°, façade %.1f mm (lèvre du chapeau %.1f mm)"
        % (p["larg"], p["prof"], p["haut"], p["alpha"], p["ls_f"] - p["s_nose"], p["y_top"] - p["y_cap"]),
        "Baies : HP %.0f (axe X = %.1f, s = %.1f), carte %.1f (centre X = %.1f, écran s = %.1f)"
        % (p["bay_spk"], p["spk_x"], p["spk_s"], p["bay_board"], p["x_c"], p["win_s"]),
        "Volume intérieur ≈ %.2f L (hors composants)" % (inner / 1e6),
    ]
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += check(bodies, comps) or ["Aucune collision détectée"]
    return doc, p, bodies, comps, report


doc, p, bodies, comps, report = build()
for line in report:
    App.Console.PrintMessage(line + "\n")
if App.GuiUp:
    import FreeCADGui as Gui
    for o in doc.Objects:
        if hasattr(o, "Couleur") and o.ViewObject:
            o.ViewObject.ShapeColor = o.Couleur[:3]
        if o.TypeId in ("Sketcher::SketchObject", "PartDesign::Plane") and o.ViewObject:
            o.ViewObject.Visibility = False
    for b in bodies:
        b.ViewObject.ShapeColor = (0.80, 0.62, 0.38) if b.Name.startswith("Joue") else ((0.35, 0.4, 0.2) if b.Name == "Barrettes" else (0.12, 0.14, 0.12))
    doc.saveAs(os.path.join(out_dir(), "radio_reveil_hybride.FCStd"))
    Gui.activeDocument().activeView().viewIsometric()
    Gui.SendMsgToActiveView("ViewFit")
else:
    export(doc, p, bodies, comps)
