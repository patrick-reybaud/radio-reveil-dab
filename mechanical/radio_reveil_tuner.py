# -*- coding: utf-8 -*-
"""
Radio-réveil DAB+ : version « Tuner 1975 » (concept A), FreeCAD (Spreadsheet + Sketcher + PartDesign).

Construction :
  - tube en bois massif de 12 mm, quatre planches assemblées d'onglet à 45° (scie Festool,
    Domino dans les onglets) : dessus, dessous, deux côtés ; quatre baguettes collées à l'avant
    forment la butée de la façade (retrait de 4 mm, cadre visible de 18 mm) ;
  - tout le reste en Dibond 3 mm usiné à la CNC : façade, dos (vissé sur les chants du bois),
    plaque de base, cloison, deux étagères. Façade + base + cloison + étagères forment un tiroir
    qui porte tous les composants et entre par l'arrière jusqu'aux baguettes ;
  - Discovery tenue par les 4 vis de son écran, avec des cales de 0,6 mm (3 + 0,6 = 3,6 mm =
    hauteur du verre : le verre affleure la façade) ; poussoir du bouton bleu dans un lamage de 1 mm
    au dos de la façade ;
  - zonage CEM : à gauche le HP (FRS 8 derrière la grille emboutie Ø71), l'ampli au fond et, au-dessus
    d'une étagère, le dongle DAB près de la SMA de l'antenne ; une cloison Dibond ; à droite le secteur
    (C8 au dos -> porte-fusible -> IRM-30), le convertisseur 5 V et, sur l'étagère haute, l'ESP32 dont
    l'antenne regarde le côté en bois.

Les fonctions communes (esquisses contraintes, HP, IRM-30, ampli, ESP32, convertisseur, DXF) sont
dans radio_lib.py, à côté de cette macro.

Repère : X = largeur (0 = face extérieure du côté gauche), Y = profondeur (0 = chant avant du bois),
Z = hauteur (0 = dessous du bois).

Lancement :
  - dans FreeCAD : Macro > Macros… > Exécuter (construit le document, sans les exports) ;
  - en ligne de commande, depuis ce dossier :
      freecadcmd -c "exec(open('radio_reveil_tuner.py').read())"
    écrit radio_reveil_tuner.FCStd, .step, dibond_tuner.dxf et rallonge_bouton.stl.
"""
import importlib
import math
import os
import sys

import FreeCAD as App
import Part
from FreeCAD import Vector as V

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import radio_lib  # noqa: E402  (fonctions communes, à côté de cette macro)
importlib.reload(radio_lib)   # FreeCAD garde les modules en mémoire d'une exécution à l'autre
from radio_lib import (Sk, origin, plane, pad, pocket, polar, eval_expr, prim, at, container, box_at, feat,  # noqa: E402
                       rounded_box, terminal_block, build_speaker, build_irm30, build_dcdc, build_ampli, build_esp32,
                       build_disco_simple, face_outline, write_dxf, out_dir, DISCO_STEP)

DOC_NAME = "RadioReveilTuner"

PARAMS = [
    ("# Bois et Dibond", None, ""),
    ("t_w", "18", "planches du tube (dessus, dessous, côtés), assemblées d'onglet"),
    ("Dw", "122", "profondeur du bois (le dos Dibond se visse sur les chants arrière)"),
    ("rb", "7", "feuillure avant : largeur (la façade y repose ; cadre bois visible = t_w - rb)"),
    ("rec", "4", "retrait de la façade derrière le chant avant (feuillure : rec + t_d de profondeur)"),
    ("r_top", "8", "arrondi des deux arêtes du dessus (défonceuse, après collage)"),
    ("t_b", "12", "planche du bas, entre les côtés, cachée derrière la façade"),
    ("t_d", "3", "Dibond"),
    ("gap", "0.5", "jeu des pièces Dibond dans le tube"),
    ("bay_spk", "100", "baie du HP (à gauche de la cloison)"),
    ("play", "2", "jeu de la carte dans sa baie"),
    ("board_z0", "=t_b + 1", "bas du PCB de la carte, 1 mm au-dessus de la planche du bas"),
    ("mtop", "12", "façade visible au-dessus du verre"),
    ("# Carte STM32H747I-DISCO (modèle SolidWorks)", None, ""),
    ("pcb_w", "127", "PCB principal"), ("pcb_h", "88", ""), ("pcb_t", "1.5748", ""),
    ("conn_over", "2.5", "connecteur qui dépasse du PCB"),
    ("glass_to_pcb", "13.1748", "face du verre -> face avant du PCB principal"),
    ("back_comp", "9", "composants au dos du PCB principal"),
    ("glass_x0", "-53.93", "verre (repère carte)"), ("glass_x1", "52.73", ""), ("glass_z0", "-44", ""), ("glass_z1", "15.73", ""),
    ("act_dy", "-14.13", "centre zone active / centre PCB, Z carte"), ("act_dx", "-0.6", ""),
    ("screw_dx", "58.42", "vis de l'écran : X = ±screw_dx"), ("screw_z1", "-27.19", ""), ("screw_z2", "10.51", ""),
    ("screw_hole", "4.5", "perçage des vis d'écran (M4 probable) [À VÉRIFIER]"),
    ("glass_h", "3.6", "le verre dépasse le PCB écran de cette hauteur"),
    ("cale_d", "9", "cales sous les vis d'écran, Ø ext"),
    ("disco_rot", "180", "180 = écran en haut, boutons en bas"),
    ("win_clear", "0.3", "jeu fenêtre / verre"),
    ("# Bouton bleu B1, poussoir", None, ""),
    ("btn_bx", "38.8", "centre du bouton / centre PCB, X carte"), ("btn_bz", "36", ""), ("btn_cap", "10.06", ""),
    ("plunger_d", "7", "rallonge du bouton (capuchon bleu retiré) : Ø de la tige"),
    ("plunger_proud", "1.5", "saillie hors de la façade"),
    ("stem_s", "2.5", "carré de l'interrupteur, sous le capuchon bleu"),
    ("stem_h", "6", "haut du carré au-dessus du PCB [À MESURER]"),
    ("sock_d", "3", "profondeur d'emboîtement sur le carré"),
    ("sock_fit", "0.05", "jeu du carré (serrage à adapter à l'imprimante)"),
    ("# Haut-parleur Visaton FRS 8 et grille emboutie", None, ""),
    ("spk_frame", "78", ""), ("spk_corner_r", "18", ""), ("spk_cut", "73", ""), ("spk_depth", "40", ""),
    ("spk_flange", "4.6", ""), ("spk_gasket", "2.6", ""), ("spk_basket", "71", ""), ("spk_mag", "60", ""),
    ("spk_mag_h", "15.5", ""), ("spk_hole_diag", "84", "4 lumières sur Ø84"),
    ("spk_screw", "4.3", "4 vis M4 à tête fraisée sous la collerette"),
    ("grille_cut", "71", "perçage de la grille emboutie"),
    ("grille_od", "80", "collerette [À MESURER]"), ("grille_t", "0.8", "épaisseur de la collerette [À MESURER]"),
    ("grille_dome", "2.5", "flèche du bombé [À MESURER]"),
    ("# Alimentation", None, ""),
    ("irm30_l", "91", "IRM-30-12ST, pattes comprises"), ("irm30_body", "80", ""), ("irm30_w", "39.5", ""), ("irm30_h", "28.5", ""),
    ("irm30_hole", "3.4", ""), ("irm30_hole_x", "2.75", ""), ("irm30_hole_dy", "11.5", ""),
    ("dcdc_l", "53", "convertisseur Bauer 12 -> 5 V [À MESURER]"), ("dcdc_body", "45", ""), ("dcdc_w", "27", ""), ("dcdc_h", "14", ""),
    ("fuse_d", "12", "porte-fusible précâblé : corps"), ("fuse_cap_d", "15", "capuchon"), ("fuse_body", "30", ""), ("fuse_cap", "15", ""),
    ("fuse_h", "12", "axe du porte-fusible au-dessus de la plaque de base"), ("eq_t", "1.5", "équerre alu"),
    ("c8_cut_w", "20", "découpe C8 dans le dos [À MESURER]"), ("c8_cut_h", "13.5", ""), ("c8_pitch", "28", ""),
    ("c8_body_w", "27", ""), ("c8_body_h", "20", ""), ("c8_body_in", "16", "C8 : corps + cosses à l'intérieur"),
    ("# Autres modules", None, ""),
    ("amp_w", "35", "TPA3118 [À MESURER]"), ("amp_d", "45", ""), ("amp_h", "12", ""),
    ("esp_w", "68", "ESP32-Audio-Kit [À MESURER]"), ("esp_ant", "6", ""), ("esp_d", "82", ""), ("esp_t", "1.6", ""),
    ("esp_comp", "7", ""), ("esp_standoff", "3", ""), ("esp_hole", "3.2", ""), ("esp_hole_in", "3.5", ""),
    ("dongle_w", "70", "dongle DAB [À MESURER]"), ("dongle_d", "22", ""), ("dongle_h", "10", ""),
    ("sma_hole", "6.5", "traversée SMA dans le dos"), ("sma_barrel", "21", ""), ("ant_d", "8", ""), ("ant_fold", "153", "antenne repliée"),
    ("shelf_g_z", "70", "étagère gauche (dongle au-dessus, ampli dessous)"),
    ("shelf_d_z", "88", "étagère droite (ESP32)"),
    ("# Valeurs calculées (ne pas modifier)", None, ""),
    ("flip", "=cos(disco_rot)", ""),
    ("bay_board", "=pcb_w + conn_over + 2 * play", "baie de la carte"),
    ("larg", "=2 * t_w + bay_spk + t_d + bay_board", "largeur hors tout"),
    ("haut", "=ceil(max(board_z0 + pcb_h + mtop + t_w - rb; win_z + spk_frame / 2 + 0.5 + t_w))",
     "hauteur hors tout : marge au-dessus du verre, et cadre du HP dans le tube"),
    ("prof", "=Dw + t_d", "profondeur hors tout"),
    ("x_part", "=t_w + bay_spk", "cloison (face gauche)"),
    ("x_c", "=larg - t_w - play - pcb_w / 2", "centre du PCB, contre le côté droit"),
    ("z_c", "=board_z0 + pcb_h / 2", "centre du PCB en hauteur"),
    ("d_stack", "=glass_to_pcb + pcb_t + back_comp + 0.1", "épaisseur de l'empilement carte"),
    ("y_disco", "=rec + d_stack", "arrière de la carte"),
    ("win_z", "=z_c + flip * act_dy", "centre de l'écran"), ("win_xc", "=x_c + flip * act_dx", ""),
    ("win_x0", "=x_c + min(flip * glass_x0; flip * glass_x1) - win_clear", "fenêtre"),
    ("win_x1", "=x_c + max(flip * glass_x0; flip * glass_x1) + win_clear", ""),
    ("win_z0", "=z_c + min(flip * glass_z0; flip * glass_z1) - win_clear", ""),
    ("win_z1", "=z_c + max(flip * glass_z0; flip * glass_z1) + win_clear", ""),
    ("vis_z1", "=z_c + flip * screw_z1", "vis d'écran"), ("vis_z2", "=z_c + flip * screw_z2", ""),
    ("btn_x", "=x_c + flip * btn_bx", "poussoir"), ("btn_z", "=z_c + flip * btn_bz", ""),
    ("ext_len", "=glass_to_pcb + plunger_proud - stem_h + sock_d", "longueur de la rallonge à imprimer"),
    ("plunger_hole", "=plunger_d + 0.4", ""),
    ("spk_x", "=t_w + bay_spk / 2", "axe du HP"), ("spk_z", "=win_z", "HP aligné sur l'écran"),
    ("spk_hole_r", "=spk_hole_diag / 2 / sqrt(2)", ""),
    ("base_z", "=t_b + t_d", "dessus de la plaque de base"),
    ("base_y0", "=y_disco + 4", "bord avant de la plaque de base"),
    ("part_y0", "=y_disco + 2", "bord avant de la cloison"),
    ("mag_back", "=rec + t_d + spk_depth", "arrière de l'aimant"),
    ("shelf_g_y0", "=mag_back + 3", ""),
    ("irm30_x", "=larg - t_w - 2 - irm30_l", "IRM-30 au fond à droite, contre l'arrière"),
    ("irm30_y", "=Dw - 15 - irm30_w", ""),
    ("dcdc_x", "=larg - t_w - 14 - dcdc_l", "convertisseur devant l'IRM-30, près de sa sortie 12 V (place des fils)"),
    ("dcdc_y", "=base_y0 + 3", ""),
    ("fuse_x", "=x_part + t_d + 15", "porte-fusible, axe le long de Y, capuchon vers le dos"),
    ("fuse_y", "=Dw - 37", "équerre du porte-fusible"),
    ("c8_x", "=x_part + t_d + 20", "embase C8 au dos, en bas à gauche de la zone droite"), ("c8_z", "=60", ""),
    ("amp_x", "=t_w + 8", "ampli au fond de la baie HP"), ("amp_y", "=shelf_g_y0 + 10", ""),
    ("esp_x1", "=larg - t_w - 1.5", "bout de l'antenne de l'ESP32, contre le côté droit en bois"),
    ("esp_y0", "=base_y0 + 1", ""),
    ("dongle_x", "=t_w + 13", "dongle sur l'étagère gauche"), ("dongle_y", "=Dw - 15 - dongle_d", ""),
    ("sma_x", "=t_w + 28", "SMA de l'antenne au dos, en haut à gauche"), ("sma_z", "=haut - t_w - 22", ""),
]


def make_params(doc):
    ss = doc.addObject("Spreadsheet::Sheet", "Params")
    ss.set("A1", "Paramètre"); ss.set("B1", "Valeur"); ss.set("C1", "Commentaire")
    for row, (alias, value, comment) in enumerate(PARAMS, start=2):
        ss.set("A%d" % row, alias)
        if value is not None:
            ss.set("B%d" % row, value); ss.setAlias("B%d" % row, alias); ss.set("C%d" % row, comment)
    ss.setColumnWidth("A", 150); ss.setColumnWidth("C", 380)
    doc.recompute()
    return ss


# ---------------------------------------------------------------------------------------------
# Bois
# ---------------------------------------------------------------------------------------------
def round_corner(body, pl, name, p, side):
    """Poche « congé » sur l'arête haute gauche (side = 'G') ou droite ('D') : carré r x r moins le
    quart de cercle, traversant sur toute la profondeur. Chaque planche enlève sa part."""
    r, W, H = p["r_top"], p["larg"], p["haut"]
    s = Sk(body, "Esq_" + name, pl)
    sk = s.sk
    if side == "G":
        c, a0, a1 = (r, H - r), math.pi / 2, math.pi            # arc de (r, H) à (0, H - r)
        l1 = s.line((0, H - r), (0, H)); l2 = s.line((0, H), (r, H))
        arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), r), a0, a1))
        s.c("Coincident", l1, 1, arc, 2); s.c("Coincident", l1, 2, l2, 1); s.c("Coincident", l2, 2, arc, 1)
        s.place(l1, 2, 0, H, None, "Params.haut")
    else:
        c, a0, a1 = (W - r, H - r), 0, math.pi / 2              # arc de (W, H - r) à (W - r, H)
        l1 = s.line((W, H - r), (W, H)); l2 = s.line((W, H), (W - r, H))
        arc = sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), r), a0, a1))
        s.c("Coincident", l1, 1, arc, 1); s.c("Coincident", l1, 2, l2, 1); s.c("Coincident", l2, 2, arc, 2)
        s.place(l1, 2, W, H, "Params.larg", "Params.haut")
    s.dim("Radius", (arc,), r, "Params.r_top")
    # extrémités de l'arc cotées (pas le centre : cela éviterait une tangence dégénérée au solveur)
    if side == "G":
        s.place(l1, 1, 0, H - r, None, "Params.haut - Params.r_top")
        s.place(l2, 2, r, H, "Params.r_top", "Params.haut")
    else:
        s.place(l1, 1, W, H - r, "Params.larg", "Params.haut - Params.r_top")
        s.place(l2, 2, W - r, H, "Params.larg - Params.r_top", "Params.haut")
    pocket(body, name, sk, through=True)


def build_wood(doc, p):
    """Quatre planches d'onglet (trapèzes extrudés sur Dw), feuillure avant pour la façade,
    arêtes du dessus arrondies."""
    t = p["t_w"]
    W, H = p["larg"], p["haut"]
    boards = {
        "Dessus": ([(0, H), (W, H), (W - t, H - t), (t, H - t)],
                   [(None, "Params.haut"), ("Params.larg", "Params.haut"), ("Params.larg - Params.t_w", "Params.haut - Params.t_w"), ("Params.t_w", "Params.haut - Params.t_w")]),
        "Cote_G": ([(0, 0), (0, H), (t, H - t), (t, 0)],
                   [(None, None), (None, "Params.haut"), ("Params.t_w", "Params.haut - Params.t_w"), ("Params.t_w", None)]),
        "Cote_D": ([(W, 0), (W - t, 0), (W - t, H - t), (W, H)],
                   [("Params.larg", None), ("Params.larg - Params.t_w", None), ("Params.larg - Params.t_w", "Params.haut - Params.t_w"), ("Params.larg", "Params.haut")]),
    }
    bodies = []
    for name, (pts, ex) in boards.items():
        body = doc.addObject("PartDesign::Body", name)
        pl = plane(body, "Plan_avant_" + name, V(0, 0, 0), 90, {})
        s = Sk(body, "Esq_" + name, pl)
        s.polygon(pts, ex)
        pad(body, "Planche_" + name, s.sk, p["Dw"], "Params.Dw", reversed_=True)
        # Feuillure avant : l'ouverture agrandie de rb, sur rec + t_d de profondeur.
        rb = p["rb"]
        s = Sk(body, "Esq_Feuillure_" + name, pl)
        s.rect2(t - rb, -1, W - t + rb, H - t + rb, "Params.t_w - Params.rb", "-1",
                "Params.larg - Params.t_w + Params.rb", "Params.haut - Params.t_w + Params.rb")
        pocket(body, "Feuillure_" + name, s.sk, p["rec"] + p["t_d"], "Params.rec + Params.t_d")
        if name in ("Dessus", "Cote_G"):
            round_corner(body, pl, "Arrondi_G_" + name, p, "G")
        if name in ("Dessus", "Cote_D"):
            round_corner(body, pl, "Arrondi_D_" + name, p, "D")
        bodies.append(body)
    # Planche du bas : entre les côtés (bout à bout, Domino), chant avant contre le dos de la façade.
    body = doc.addObject("PartDesign::Body", "Dessous")
    pl = vplane(body, "Plan_dessous", p["rec"] + p["t_d"], "Params.rec + Params.t_d")
    s = Sk(body, "Esq_Dessous", pl)
    s.rect2(t, 0, W - t, p["t_b"], "Params.t_w", None, "Params.larg - Params.t_w", "Params.t_b")
    pad(body, "Planche_Dessous", s.sk, p["Dw"] - p["rec"] - p["t_d"], "Params.Dw - Params.rec - Params.t_d", reversed_=True)
    bodies.append(body)
    return bodies


# ---------------------------------------------------------------------------------------------
# Dibond
# ---------------------------------------------------------------------------------------------
def vplane(body, name, y, ex_y):
    """Plan vertical en Y = y (normale -Y : un pad « reversed » part vers +Y)."""
    return plane(body, name, V(0, y, 0), 90, {"Base.y": ex_y})


def holes(body, sup, name, pts, d, ex_d, off=None, off_ex=None):
    s = Sk(body, "Esq_" + name, sup, off, off_ex)
    for x, z, ex_x, ex_z in pts:
        s.circle(x, z, d, ex_d, ex_x, ex_z)
    pocket(body, name, s.sk, through=True)


def build_facade(doc, p):
    body = doc.addObject("PartDesign::Body", "Facade")
    pl = vplane(body, "Plan_facade", p["rec"], "Params.rec")
    g = p["gap"]
    s = Sk(body, "Esq_Facade", pl)
    s.rect2(p["t_w"] - p["rb"] + g, g, p["larg"] - p["t_w"] + p["rb"] - g, p["haut"] - p["t_w"] + p["rb"] - g,
            "Params.t_w - Params.rb + Params.gap", "Params.gap", "Params.larg - Params.t_w + Params.rb - Params.gap",
            "Params.haut - Params.t_w + Params.rb - Params.gap")
    pad(body, "Plaque_facade", s.sk, p["t_d"], "Params.t_d", reversed_=True)
    # 4 vis apparentes aux coins, dans les épaulements de la feuillure des côtés.
    pts = []
    for ex_x in ("Params.t_w - Params.rb / 2", "Params.larg - Params.t_w + Params.rb / 2"):
        for ex_z in ("Params.gap + Params.rb / 2", "Params.haut - Params.t_w + Params.rb / 2"):
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_facade", pts, 3.4, "3.4")
    s = Sk(body, "Esq_Fenetre", pl)
    s.rect2(p["win_x0"], p["win_z0"], p["win_x1"], p["win_z1"], "Params.win_x0", "Params.win_z0", "Params.win_x1", "Params.win_z1")
    pocket(body, "Fenetre", s.sk, through=True)
    pts = []
    for ex_x in ("Params.x_c - Params.screw_dx", "Params.x_c + Params.screw_dx"):
        for ex_z in ("Params.vis_z1", "Params.vis_z2"):
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_ecran", pts, p["screw_hole"], "Params.screw_hole")
    holes(body, pl, "Grille", [(p["spk_x"], p["spk_z"], "Params.spk_x", "Params.spk_z")], p["grille_cut"], "Params.grille_cut")
    pts = []
    for sx in ("-", "+"):
        for sz in ("-", "+"):
            ex_x, ex_z = "Params.spk_x %s Params.spk_hole_r" % sx, "Params.spk_z %s Params.spk_hole_r" % sz
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_HP", pts, p["spk_screw"], "Params.spk_screw")
    # Fraisages à 90° (Ø8,6) pour les têtes fraisées, cachées sous la collerette de la grille.
    for k, (x, z, ex_x, ex_z) in enumerate(pts):
        cone = body.newObject("PartDesign::SubtractiveCone", "Fraisage_HP%d" % k)
        cone.Radius1, cone.Radius2, cone.Height = 4.3, p["spk_screw"] / 2, 4.3 - p["spk_screw"] / 2
        cone.Placement = App.Placement(V(x, p["rec"] - 0.01, z), App.Rotation(V(1, 0, 0), -90))
    holes(body, pl, "Poussoir", [(p["btn_x"], p["btn_z"], "Params.btn_x", "Params.btn_z")], p["plunger_hole"], "Params.plunger_hole")
    return body, pl


def build_dos(doc, p):
    body = doc.addObject("PartDesign::Body", "Dos")
    pl = vplane(body, "Plan_dos", p["Dw"], "Params.Dw")
    s = Sk(body, "Esq_Dos", pl)
    s.rect2(0, 0, p["larg"], p["haut"], None, None, "Params.larg", "Params.haut")
    pad(body, "Plaque_dos", s.sk, p["t_d"], "Params.t_d", reversed_=True)
    # 8 vis dans les chants du bois (à t_w / 2 du bord).
    W, H, t = p["larg"], p["haut"], p["t_w"]
    pts = []
    for ex_x in ("Params.t_w / 2", "Params.larg / 3", "2 * Params.larg / 3", "Params.larg - Params.t_w / 2"):
        for ex_z in ("Params.t_b / 2", "Params.haut - Params.t_w / 2"):
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_z), ex_x, ex_z))
    holes(body, pl, "Vis_dos", pts, 3.2, "3.2")
    # Embase C8 + 2 vis, traversée SMA.
    s = Sk(body, "Esq_C8", pl)
    s.rect(p["c8_x"] - p["c8_cut_w"] / 2, p["c8_z"] - p["c8_cut_h"] / 2, p["c8_cut_w"], p["c8_cut_h"],
           "Params.c8_x - Params.c8_cut_w / 2", "Params.c8_z - Params.c8_cut_h / 2", "Params.c8_cut_w", "Params.c8_cut_h")
    for ex_x in ("Params.c8_x - Params.c8_pitch / 2", "Params.c8_x + Params.c8_pitch / 2"):
        s.circle(eval_expr(p, ex_x), p["c8_z"], 3, "3", ex_x, "Params.c8_z")
    pocket(body, "Decoupe_C8", s.sk, through=True)
    holes(body, pl, "SMA", [(p["sma_x"], p["sma_z"], "Params.sma_x", "Params.sma_z")], p["sma_hole"], "Params.sma_hole")
    # Ouïes : fentes 3 x 25 au-dessus de l'IRM-30, de l'ampli et en haut (convection).
    s = Sk(body, "Esq_Ouies", pl)
    groups = ((p["irm30_x"] + 8, p["t_b"] + 8, 9), (p["amp_x"] + 2, p["t_b"] + 8, 4), (p["larg"] - p["t_w"] - 82, p["haut"] - p["t_w"] - 30, 9))
    for x0, z0, n in groups:
        for i in range(n):
            x = x0 + 8 * i
            s.rect(x, z0, 3, 22, "%.2f" % x, "%.2f" % z0, "3", "22")
    pocket(body, "Ouies", s.sk, through=True)
    return body, pl


def build_base(doc, p):
    """Plaque de base du tiroir, vissée dans le dessous en bois ; porte IRM-30, convertisseur, ampli, porte-fusible."""
    body = doc.addObject("PartDesign::Body", "Base")
    sup = origin(body, "XY_Plane")
    off = App.Placement(V(0, 0, p["t_b"]), App.Rotation()); off_ex = {"Base.z": "Params.t_b"}
    g = p["gap"]
    s = Sk(body, "Esq_Base", sup, off, off_ex)
    s.rect2(p["t_w"] + g, p["base_y0"], p["larg"] - p["t_w"] - g, p["Dw"] - g,
            "Params.t_w + Params.gap", "Params.base_y0", "Params.larg - Params.t_w - Params.gap", "Params.Dw - Params.gap")
    pad(body, "Plaque_base", s.sk, p["t_d"], "Params.t_d")
    pts = []
    for ex_x in ("Params.irm30_x + Params.irm30_hole_x", "Params.irm30_x + Params.irm30_l - Params.irm30_hole_x"):
        for ex_y in ("Params.irm30_y + Params.irm30_w / 2 - Params.irm30_hole_dy", "Params.irm30_y + Params.irm30_w / 2 + Params.irm30_hole_dy"):
            pts.append((eval_expr(p, ex_x), eval_expr(p, ex_y), ex_x, ex_y))
    for x, y in base_screws(p) + [(p["dcdc_x"] + 2.2, p["dcdc_y"] + p["dcdc_w"] / 2), (p["dcdc_x"] + p["dcdc_l"] - 2.2, p["dcdc_y"] + p["dcdc_w"] / 2),
                                  (p["fuse_x"] - 7, p["fuse_y"] + 9), (p["fuse_x"] + 7, p["fuse_y"] + 9)]:
        pts.append((x, y, "%.2f" % x, "%.2f" % y))
    holes(body, sup, "Trous_base", pts, 3.4, "3.4", off, off_ex)
    return body


def build_cloison(doc, p):
    body = doc.addObject("PartDesign::Body", "Cloison")
    yz = origin(body, "YZ_Plane")
    off = App.Placement(V(0, 0, p["x_part"]), App.Rotation()); off_ex = {"Base.z": "Params.x_part"}
    s = Sk(body, "Esq_Cloison", yz, off, off_ex)
    s.rect2(p["part_y0"], p["base_z"], p["Dw"] - p["gap"], p["haut"] - p["t_w"] - p["gap"],
            "Params.part_y0", "Params.base_z", "Params.Dw - Params.gap", "Params.haut - Params.t_w - Params.gap")
    pad(body, "Plaque_cloison", s.sk, p["t_d"], "Params.t_d")
    # Passe-fils (12 V de l'ampli, 5 V, audio) en bas et au milieu.
    s = Sk(body, "Esq_Passe_fils", yz, off, off_ex)
    for ex_y, ex_z in (("Params.Dw - 30", "Params.base_z + 12"), ("Params.part_y0 + 25", "Params.base_z + 40")):
        s.circle(eval_expr(p, ex_y), eval_expr(p, ex_z), 10, "10", ex_y, ex_z)
    pocket(body, "Passe_fils", s.sk, through=True)
    return body


def build_shelf(doc, p, name, x0, x1, y0, ex_x0, ex_x1, ex_y0, ex_z, hole_pts=()):
    body = doc.addObject("PartDesign::Body", name)
    sup = origin(body, "XY_Plane")
    z = eval_expr(p, ex_z)
    off = App.Placement(V(0, 0, z), App.Rotation()); off_ex = {"Base.z": ex_z}
    s = Sk(body, "Esq_" + name, sup, off, off_ex)
    s.rect2(x0, y0, x1, p["Dw"] - p["gap"], ex_x0, ex_y0, ex_x1, "Params.Dw - Params.gap")
    pad(body, "Plaque_" + name, s.sk, p["t_d"], "Params.t_d")
    if hole_pts:
        holes(body, sup, "Trous_" + name, [(x, y, "%.2f" % x, "%.2f" % y) for x, y in hole_pts], 3.4, "3.4", off, off_ex)
    return body


# ---------------------------------------------------------------------------------------------
# Composants
# ---------------------------------------------------------------------------------------------
METAL = (0.7, 0.7, 0.72)


def extension_shape(p):
    """Rallonge : tige Ø plunger_d de longueur ext_len, carré femelle stem_s + jeu sur sock_d au bas,
    dessus légèrement arrondi. Origine : centre de la face basse."""
    L, r = p["ext_len"], p["plunger_d"] / 2
    s = Part.makeCylinder(r, L)
    try:
        s = s.makeFillet(0.8, [e for e in s.Edges if e.BoundBox.ZMin > L - 0.01])
    except Exception:
        pass
    a = p["stem_s"] + 2 * p["sock_fit"]
    return s.cut(Part.makeBox(a, a, p["sock_d"] + 0.01, V(-a / 2, -a / 2, -0.01)))


def build_grille_emboutie(doc, part, p):
    """Collerette posée sur la façade et dôme perforé bombé vers l'extérieur (perforations non dessinées)."""
    R, r = p["grille_od"] / 2, p["grille_cut"] / 2
    ring = Part.makeCylinder(R, p["grille_t"]).cut(Part.makeCylinder(r - 1.5, 3, V(0, 0, -1)))
    feat(doc, part, "Grille_collerette", ring, (0.2, 0.2, 0.22))
    h = p["grille_dome"]
    rs = ((r - 1.5) ** 2 + h ** 2) / (2 * h)
    dome = Part.makeSphere(rs, V(0, 0, h - rs)).common(Part.makeCylinder(r - 1.5, h, V(0, 0, 0)))
    shell = dome.cut(Part.makeSphere(rs - 0.6, V(0, 0, h - rs)))
    feat(doc, part, "Grille_dome", shell, (0.25, 0.26, 0.28))


def build_fuse_y(doc, part, p):
    """Porte-fusible précâblé, axe le long de Y : corps vers l'avant, capuchon vers le dos.
    Équerre alu : plaque verticale percée Ø12,5, semelle sur la plaque de base. Origine : axe, face
    avant de la plaque d'équerre ; local z = +Y (vers le dos), local y = -Z."""
    black, alu = (0.08, 0.08, 0.08), (0.75, 0.76, 0.78)
    h = p["fuse_h"]
    feat(doc, part, "Fusible_corps", Part.makeCylinder(p["fuse_d"] / 2, p["fuse_body"], V(0, 0, -p["fuse_body"])), black)
    feat(doc, part, "Fusible_capuchon", Part.makeCylinder(p["fuse_cap_d"] / 2, p["fuse_cap"], V(0, 0, p["eq_t"])), black)
    for i in range(2):
        feat(doc, part, "Fusible_fil%d" % i, Part.makeCylinder(0.9, 10, V(-2.5 + 5 * i, 0, -p["fuse_body"] - 10)), (0.8, 0.1, 0.1))
    plate = Part.makeBox(24, h + 10, p["eq_t"], V(-12, -10, 0)).cut(Part.makeCylinder(p["fuse_d"] / 2 + 0.25, 4, V(0, 0, -1)))
    foot = Part.makeBox(24, p["eq_t"], 16, V(-12, h - p["eq_t"], 0))
    for x in (-7, 7):
        foot = foot.cut(Part.makeCylinder(1.7, 4, V(x, h - p["eq_t"] - 1, 9), V(0, 1, 0)))
    feat(doc, part, "Equerre_fusible", plate.fuse(foot), alu)


def build_antenna_back(doc, part, p):
    """Antenne télescopique repliée, dressée derrière le dos. Origine : axe SMA, face extérieure du dos."""
    chrome = (0.82, 0.83, 0.86)
    feat(doc, part, "Ant_ecrou_SMA", Part.makeCylinder(4.2, 8, V(0, 6, 0), V(0, 1, 0)), chrome)
    feat(doc, part, "Ant_rotule", Part.makeCylinder(4.5, 9, V(0, 14, 0), V(0, 1, 0)).fuse(Part.makeSphere(4.5, V(0, 23, 0))), chrome)
    hgt = p["ant_fold"] - 22
    feat(doc, part, "Ant_brin", Part.makeCylinder(p["ant_d"] / 2, hgt, V(0, 23, 0)), chrome)
    feat(doc, part, "Ant_bout", Part.makeSphere(2.5, V(0, 23, hgt)), chrome)


# ---------------------------------------------------------------------------------------------
# Visserie : têtes bombées ou fraisées à empreinte cruciforme, écrous hexagonaux
# ---------------------------------------------------------------------------------------------
INOX = (0.80, 0.81, 0.83)


def screw_shape(d, L, head="bombee"):
    """Vis d'axe Z : dessus de la tête en z = 0 (bombée : tête au-dessus, de 0 à k ; fraisée : tête
    noyée sous z = 0), tige jusqu'à z = -L (longueur sous tête). Empreinte cruciforme."""
    if head == "fraisee":
        dk = 2 * d
        hk = (dk - d) / 2
        s = Part.makeCone(d / 2, dk / 2, hk, V(0, 0, -hk)).fuse(Part.makeCylinder(d / 2 * 0.97, L - hk, V(0, 0, -L)))
        top, dep = 0.0, 0.45 * d
    else:
        dk, k = 1.9 * d, 0.6 * d
        h = Part.makeCylinder(dk / 2, k)
        try:
            h = h.makeFillet(0.7 * k, [e for e in h.Edges if e.BoundBox.ZMin > k - 0.01])
        except Exception:
            pass
        s = h.fuse(Part.makeCylinder(d / 2 * 0.97, L, V(0, 0, -L)))
        top, dep = k, 0.5 * k
    w, ln = 0.22 * d, 0.55 * dk
    for ang in (0, 90):
        b = Part.makeBox(ln, w, dep + 1, V(-ln / 2, -w / 2, top - dep))
        b.rotate(V(0, 0, 0), V(0, 0, 1), ang)
        s = s.cut(b)
    return s


def nut_shape(d):
    """Écrou hexagonal d'axe Z, de z = 0 à z = m."""
    sf = {3: 5.5, 4: 7.0}.get(int(d), 1.75 * d)
    m = 0.8 * d
    rc = sf / math.sqrt(3)
    hexa = Part.Face(Part.makePolygon([V(rc * math.cos(math.radians(60 * k)), rc * math.sin(math.radians(60 * k)), 0) for k in range(7)]))
    return hexa.extrude(V(0, 0, m)).cut(Part.makeCylinder(d / 2, m + 2, V(0, 0, -1))), m


def add_screw(doc, part, name, d, L, head, pos, direction=V(0, 0, -1)):
    """Pose une vis : pos = centre du dessus de la tête (ou de la face d'appui pour une fraisée),
    direction = sens de vissage."""
    o = feat(doc, part, name, screw_shape(d, L, head), INOX)
    o.Placement = App.Placement(pos, App.Rotation(V(0, 0, -1), direction))
    return o


def add_nut(doc, part, name, d, pos, direction=V(0, 0, 1)):
    """Écrou : pos = centre de sa face d'appui, direction = vers l'extérieur de la face d'appui."""
    shape, m = nut_shape(d)
    o = feat(doc, part, name, shape, INOX)
    o.Placement = App.Placement(pos, App.Rotation(V(0, 0, 1), direction))
    return o


def build_visserie(doc, g, p):
    """Vis du dos, de la C8, de l'IRM-30, de la base, du convertisseur, de l'ESP32 et de l'équerre
    du porte-fusible (repère global)."""
    vis = container(doc, None, "Visserie", at(0, 0, 0), {})
    g.addObject(vis)
    Y, Zm = V(0, -1, 0), V(0, 0, -1)
    # Dos : 8 vis à bois Ø3 x 20 dans les chants du bois.
    k = 0
    for ex_x in ("Params.t_w / 2", "Params.larg / 3", "2 * Params.larg / 3", "Params.larg - Params.t_w / 2"):
        for ex_z in ("Params.t_b / 2", "Params.haut - Params.t_w / 2"):
            add_screw(doc, vis, "Vis_dos%d" % k, 3, 20, "bombee", V(eval_expr(p, ex_x), p["prof"], eval_expr(p, ex_z)), Y)
            k += 1
    # C8 : 2 vis M3 x 12 depuis l'extérieur (sur la bride), écrous dedans.
    for i, sx in enumerate((-1, 1)):
        x = p["c8_x"] + sx * p["c8_pitch"] / 2
        add_screw(doc, vis, "Vis_C8_%d" % i, 3, 12, "bombee", V(x, p["prof"] + 2, p["c8_z"]), Y)
        add_nut(doc, vis, "Ecrou_C8_%d" % i, 3, V(x, p["Dw"], p["c8_z"]), V(0, -1, 0))
    # IRM-30 : 4 vis à bois Ø3 x 14 à travers ses pattes et la base, dans la planche du bas.
    zt = p["base_z"] + 2
    for i, x in enumerate((p["irm30_x"] + p["irm30_hole_x"], p["irm30_x"] + p["irm30_l"] - p["irm30_hole_x"])):
        for j, sy in enumerate((-1, 1)):
            y = p["irm30_y"] + p["irm30_w"] / 2 + sy * p["irm30_hole_dy"]
            add_screw(doc, vis, "Vis_IRM_%d%d" % (i, j), 3, 14, "bombee", V(x, y, zt), Zm)
    # Base : 4 vis à bois Ø3,5 x 12 (planche du bas de 12 : pas de pointe dessous).
    for i, (x, y) in enumerate(base_screws(p)):
        add_screw(doc, vis, "Vis_base%d" % i, 3.5, 12, "bombee", V(x, y, p["base_z"]), Zm)
    # Convertisseur : 2 vis à bois Ø3 x 12 dans ses pattes.
    for i, x in enumerate((p["dcdc_x"] + 2.2, p["dcdc_x"] + p["dcdc_l"] - 2.2)):
        add_screw(doc, vis, "Vis_DCDC%d" % i, 3, 12, "bombee", V(x, p["dcdc_y"] + p["dcdc_w"] / 2, p["base_z"] + 1.5), Zm)
    # ESP32 : 4 vis M3 x 10 sur entretoises, écrous sous l'étagère.
    zp = p["shelf_d_z"] + p["t_d"] + p["esp_standoff"] + p["esp_t"]
    for i, (x, y) in enumerate(esp_holes(p)):
        add_screw(doc, vis, "Vis_ESP%d" % i, 3, 10, "bombee", V(x, y, zp), Zm)
        add_nut(doc, vis, "Ecrou_ESP%d" % i, 3, V(x, y, p["shelf_d_z"]), V(0, 0, -1))
    # Équerre du porte-fusible : 2 vis à bois Ø3 x 12 dans sa semelle.
    for i, sx in enumerate((-7, 7)):
        add_screw(doc, vis, "Vis_fusible%d" % i, 3, 12, "bombee", V(p["fuse_x"] + sx, p["fuse_y"] + 9, p["base_z"] + p["eq_t"]), Zm)
    return vis


def base_screws(p):
    return [(p["t_w"] + 20, p["base_y0"] + 8), (p["x_part"] - 20, p["base_y0"] + 8),
            (p["x_part"] + 30, p["base_y0"] + 8), (p["dcdc_x"] - 10, p["base_y0"] + 8)]


def esp_holes(p):
    a, W, D, hi = p["esp_ant"], p["esp_w"], p["esp_d"], p["esp_hole_in"]
    return [(p["esp_x1"] - ex, p["esp_y0"] + D - ey) for ex in (a + hi, a + W - hi) for ey in (hi, D - hi)]


def build_components(doc, p):
    g = doc.addObject("App::DocumentObjectGroup", "Composants")
    # Repère façade : x = X, y = Z, z = vers l'avant (-Y), origine sur la face avant de la façade.
    fac = container(doc, None, "Repere_facade", at(0, 0, 0, V(1, 0, 0), 90), {"Base.y": "Params.rec"})
    g.addObject(fac)
    rot = container(doc, fac, "Disco", at(0, 0, 0), {"Base.x": "Params.x_c", "Base.y": "Params.z_c", "Rotation.Angle": "Params.disco_rot"})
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
        for o in list(new):
            if o.TypeId == "Part::Feature" and o.Label.startswith("Vis"):
                doc.removeObject(o.Name)
            elif o.TypeId == "Part::Feature":
                for key, col in (("MB1248", (0.10, 0.35, 0.15)), ("MB1166", (0.12, 0.12, 0.14)), ("Entretoise", (0.8, 0.7, 0.3))):
                    if o.Label.startswith(key):
                        o.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = col
    else:
        build_disco_simple(doc, disco)
    # Vis d'écran M4 x 12 à tête bombée (remplacent celles d'origine) et cales de 0,6 mm entre la
    # façade et le PCB écran. Repère façade : z = 0 sur la face avant, z < 0 vers l'intérieur.
    vfa = container(doc, fac, "Visserie_facade", at(0, 0, 0), {})
    cales = container(doc, fac, "Cales_ecran", at(0, 0, 0), {})
    for i, ex_x in enumerate(("Params.x_c - Params.screw_dx", "Params.x_c + Params.screw_dx")):
        for j, ex_z in enumerate(("Params.vis_z1", "Params.vis_z2")):
            k = 2 * i + j
            x, z = eval_expr(p, ex_x), eval_expr(p, ex_z)
            add_screw(doc, vfa, "Vis_ecran%d" % k, 4, 12, "bombee", V(x, z, 0))
            ring = Part.makeCylinder(p["cale_d"] / 2, p["glass_h"] - p["t_d"]).cut(Part.makeCylinder(2.25, 2, V(0, 0, -0.5)))
            o = feat(doc, cales, "Cale%d" % k, ring, (0.9, 0.9, 0.85))
            o.Placement = App.Placement(V(x, z, -p["glass_h"]), App.Rotation())
    # 4 vis à bois Ø3 x 16 aux coins, dans les épaulements de la feuillure.
    for i, ex_x in enumerate(("Params.t_w - Params.rb / 2", "Params.larg - Params.t_w + Params.rb / 2")):
        for j, ex_z in enumerate(("Params.gap + Params.rb / 2", "Params.haut - Params.t_w + Params.rb / 2")):
            add_screw(doc, vfa, "Vis_coin%d%d" % (i, j), 3, 16, "bombee", V(eval_expr(p, ex_x), eval_expr(p, ex_z), 0))
    # HP derrière la façade, grille emboutie devant, 4 vis M4 x 16 fraisées (sous la collerette) et
    # écrous derrière le cadre du HP.
    hp = container(doc, fac, "HP", at(0, 0, 0), {"Base.x": "Params.spk_x", "Base.y": "Params.spk_z", "Base.z": "-Params.t_d"})
    build_speaker(doc, hp, p)
    gr = container(doc, fac, "Grille_HP", at(0, 0, 0), {"Base.x": "Params.spk_x", "Base.y": "Params.spk_z"})
    build_grille_emboutie(doc, gr, p)
    rh = p["spk_hole_r"]
    for i, (sx, sy) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
        x, z = p["spk_x"] + sx * rh, p["spk_z"] + sy * rh
        add_screw(doc, vfa, "Vis_HP%d" % i, 4, 16, "fraisee", V(x, z, 0))
        add_nut(doc, vfa, "Ecrou_HP%d" % i, 4, V(x, z, -(p["t_d"] + p["spk_flange"])), V(0, 0, -1))
    # Rallonge du bouton bleu (capuchon retiré) : emboîtée sur le carré de l'interrupteur, guidée par
    # le perçage de la façade, dépasse de plunger_proud. À imprimer en 3D (STL exporté).
    btn = container(doc, fac, "Poussoir_bouton", at(0, 0, 0), {"Base.x": "Params.btn_x", "Base.y": "Params.btn_z"})
    feat(doc, btn, "Rallonge_bouton", extension_shape(p), (0.75, 0.6, 0.3)).Placement = App.Placement(
        V(0, 0, -p["glass_to_pcb"] + p["stem_h"] - p["sock_d"]), App.Rotation())

    # Tiroir : modules sur la base et les étagères.
    fond = container(doc, None, "Modules", at(0, 0, 0), {})
    g.addObject(fond)
    irm = container(doc, fond, "IRM_30_12ST", at(0, 0, 0, V(0, 0, 1), 180),
                    {"Base.x": "Params.irm30_x + Params.irm30_l", "Base.y": "Params.irm30_y + Params.irm30_w", "Base.z": "Params.base_z"})
    build_irm30(doc, irm, p)
    dc = container(doc, fond, "DCDC_12_5V", at(0, 0, 0), {"Base.x": "Params.dcdc_x", "Base.y": "Params.dcdc_y", "Base.z": "Params.base_z"})
    build_dcdc(doc, dc, p)
    fz = container(doc, fond, "Porte_fusible", at(0, 0, 0, V(1, 0, 0), -90),
                   {"Base.x": "Params.fuse_x", "Base.y": "Params.fuse_y", "Base.z": "Params.base_z + Params.fuse_h"})
    build_fuse_y(doc, fz, p)
    amp = container(doc, fond, "Ampli_TPA3118", at(0, 0, 0), {"Base.x": "Params.amp_x", "Base.y": "Params.amp_y", "Base.z": "Params.base_z"})
    build_ampli(doc, amp, p)
    esp = container(doc, fond, "ESP32_Audio_Kit", at(0, 0, 0, V(0, 0, 1), 180),
                    {"Base.x": "Params.esp_x1", "Base.y": "Params.esp_y0 + Params.esp_d", "Base.z": "Params.shelf_d_z + Params.t_d"})
    build_esp32(doc, esp, p)
    dg = container(doc, fond, "Dongle_C100", at(0, 0, 0), {"Base.x": "Params.dongle_x", "Base.y": "Params.dongle_y", "Base.z": "Params.shelf_g_z + Params.t_d"})
    box_at(doc, dg, "Dongle_corps", (0.1, 0.1, 0.1), "0", "0", "0", "Params.dongle_w", "Params.dongle_d", "Params.dongle_h")

    # Au dos : C8 (bride dehors, corps dans la découpe, cosses dedans), traversée SMA + câble, antenne.
    c8 = container(doc, None, "Embase_C8", at(0, 0, 0), {})
    g.addObject(c8)
    black = (0.1, 0.1, 0.1)
    box_at(doc, c8, "C8_bride", black, "Params.c8_x - Params.c8_body_w / 2", "Params.prof", "Params.c8_z - Params.c8_body_h / 2",
           "Params.c8_body_w", "2", "Params.c8_body_h")
    box_at(doc, c8, "C8_corps", black, "Params.c8_x - Params.c8_cut_w / 2 + 0.3", "Params.Dw - Params.c8_body_in",
           "Params.c8_z - Params.c8_cut_h / 2 + 0.3", "Params.c8_cut_w - 0.6", "Params.c8_body_in + Params.t_d", "Params.c8_cut_h - 0.6")
    sma = container(doc, None, "SMA_antenne", at(0, 0, 0, V(1, 0, 0), -90), {"Base.x": "Params.sma_x", "Base.y": "Params.prof", "Base.z": "Params.sma_z"})
    g.addObject(sma)
    gold = (0.85, 0.7, 0.3)
    o = prim(doc, sma, "Cylinder", "SMA_corps", at(0, 0, 0), gold, Radius=3.2, Height="Params.sma_barrel")
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6)")
    prim(doc, sma, "Prism", "SMA_ecrou_ext", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o = prim(doc, sma, "Prism", "SMA_ecrou_int", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=2)
    o.setExpression(".Placement.Base.z", "-Params.t_d - 2")
    cab = container(doc, None, "Cable_SMB", at(0, 0, 0, V(1, 0, 0), -90), {"Base.x": "Params.sma_x", "Base.y": "Params.prof", "Base.z": "Params.sma_z"})
    g.addObject(cab)
    o = prim(doc, cab, "Prism", "Cable_ecrou_SMA", at(0, 0, 0), gold, Polygon=6, Circumradius=4.6, Height=7)
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6) - 7")
    o = prim(doc, cab, "Cylinder", "Cable_manchon", at(0, 0, 0), black, Radius=2.6, Height=6)
    o.setExpression(".Placement.Base.z", "-(Params.sma_barrel - 6) - 13")
    ant = container(doc, None, "Antenne_telescopique", at(0, 0, 0), {"Base.x": "Params.sma_x", "Base.y": "Params.prof", "Base.z": "Params.sma_z"})
    g.addObject(ant)
    build_antenna_back(doc, ant, p)
    build_visserie(doc, g, p)
    return g


# ---------------------------------------------------------------------------------------------
# Contrôles, exports
# ---------------------------------------------------------------------------------------------
def check(bodies, comps):
    msgs = []
    cross = ("Poussoir_bouton", "SMA_antenne", "Embase_C8", "Visserie", "Visserie_facade")
    for name, (s, _, key) in comps.items():
        if key in cross:
            continue
        for body in bodies:
            v = s.common(body.Shape).Volume
            if v > 0.5:
                msgs.append("COLLISION %s / %s : %.0f mm3" % (name, body.Name, v))
    items = [(n, v) for n, v in comps.items() if v[2] not in ("Visserie", "Visserie_facade", "Poussoir_bouton")]
    for i, (n1, (s1, _, k1)) in enumerate(items):
        for n2, (s2, _, k2) in items[i + 1:]:
            if k1 != k2 and s1.BoundBox.intersect(s2.BoundBox):
                v = s1.common(s2).Volume
                if v > 0.5:
                    msgs.append("COLLISION %s / %s : %.0f mm3" % (n1, n2, v))
    for i, b1 in enumerate(bodies):
        for b2 in bodies[i + 1:]:
            if b1.Shape.BoundBox.intersect(b2.Shape.BoundBox):
                v = b1.Shape.common(b2.Shape).Volume
                if v > 0.5:
                    msgs.append("COLLISION %s / %s : %.0f mm3" % (b1.Name, b2.Name, v))
    return msgs


def walk_solids(group):
    """Comme global_solids, mais les conteneurs Repere_facade et Modules ne servent pas de clé."""
    out = {}

    def walk(o, key):
        if o.TypeId in ("App::Part", "App::DocumentObjectGroup"):
            for c in o.Group:
                walk(c, key or (None if o.Name in ("Composants", "Repere_facade", "Modules") else o.Name))
        elif hasattr(o, "Shape") and not o.Shape.isNull() and o.Shape.Volume > 0:
            s = o.Shape.copy()
            s.Placement = o.getGlobalPlacement()
            out[o.Name] = (s, tuple(getattr(o, "Couleur", (0.5, 0.5, 0.5))[:3]), key or o.Name)
    walk(group, None)
    return out


def export(doc, p, bodies):
    import Import
    d = out_dir()
    doc.saveAs(os.path.join(d, "radio_reveil_tuner.FCStd"))
    parts = list(bodies) + [o for o in doc.Objects if o.TypeId.startswith("Part::")]
    Import.export(parts, os.path.join(d, "radio_reveil_tuner.step"))
    B = {b.Name: b for b in bodies}
    panels = [("facade", B["Facade"], doc.getObject("Plan_facade")),
              ("dos", B["Dos"], doc.getObject("Plan_dos")),
              ("base", B["Base"], origin(B["Base"], "XY_Plane")),
              ("cloison", B["Cloison"], origin(B["Cloison"], "YZ_Plane")),
              ("etagere_gauche", B["Etagere_G"], origin(B["Etagere_G"], "XY_Plane")),
              ("etagere_droite", B["Etagere_D"], origin(B["Etagere_D"], "XY_Plane"))]
    import Mesh
    ext = doc.getObject("Rallonge_bouton")
    Mesh.export([ext], os.path.join(d, "rallonge_bouton.stl"))
    write_dxf(os.path.join(d, "dibond_tuner.dxf"), [face_outline(b, pl) for _, b, pl in panels], p["larg"] + 40, [n for n, _, _ in panels])


def debit(p):
    """Fiche de débit du bois."""
    W, H, Dw, t, tb = p["larg"], p["haut"], p["Dw"], p["t_w"], p["t_b"]
    return [
        "Débit bois :",
        "  dessus : 1 x %.1f mm (épaisseur %.0f, largeur %.0f), onglets 45° aux deux bouts, longueur à la pointe" % (W, t, Dw),
        "  côtés : 2 x %.1f mm (épaisseur %.0f, largeur %.0f), onglet en haut, coupe d'équerre en bas" % (H, t, Dw),
        "  dessous (caché) : 1 x %.1f mm (épaisseur %.0f, largeur %.0f), entre les côtés" % (W - 2 * t, tb, Dw - p["rec"] - p["t_d"]),
        "  feuillure avant %.0f x %.0f mm à l'intérieur des côtés et du dessus ; arrondi r %.0f sur les 2 arêtes du dessus"
        % (p["rb"], p["rec"] + p["t_d"], p["r_top"]),
    ]


def build():
    if DOC_NAME in App.listDocuments():
        App.closeDocument(DOC_NAME)
    doc = App.newDocument(DOC_NAME)
    ss = make_params(doc)
    p = {alias: float(ss.get(alias)) for alias, value, _ in PARAMS if value is not None}
    wood = build_wood(doc, p)
    facade, _ = build_facade(doc, p)
    dos, _ = build_dos(doc, p)
    base = build_base(doc, p)
    cloison = build_cloison(doc, p)
    eg = build_shelf(doc, p, "Etagere_G", p["t_w"] + p["gap"], p["x_part"], p["shelf_g_y0"],
                     "Params.t_w + Params.gap", "Params.x_part", "Params.shelf_g_y0", "Params.shelf_g_z")
    ed = build_shelf(doc, p, "Etagere_D", p["x_part"] + p["t_d"], p["larg"] - p["t_w"] - p["gap"], p["base_y0"],
                     "Params.x_part + Params.t_d", "Params.larg - Params.t_w - Params.gap", "Params.base_y0", "Params.shelf_d_z",
                     esp_holes(p))
    build_components(doc, p)
    doc.recompute()
    bodies = wood + [facade, dos, base, cloison, eg, ed]
    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    comps = walk_solids(doc.getObject("Composants"))
    report = [
        "Boîtier : L %.1f x P %.0f x H %.0f mm (bois %.0f, Dibond %.0f) ; volume ≈ %.1f L"
        % (p["larg"], p["prof"], p["haut"], p["t_w"], p["t_d"], p["larg"] * p["prof"] * p["haut"] / 1e6),
        "Écran : centre X %.1f, Z %.1f ; HP : X %.1f, Z %.1f ; bois visible %.0f mm (côtés et dessus), façade jusqu'en bas"
        % (p["win_xc"], p["win_z"], p["spk_x"], p["spk_z"], p["t_w"] - p["rb"]),
        "Marges : grille / bois du dessus %.1f mm ; poussoir / bas de la façade %.1f mm ; vis d'écran droite / bois %.1f mm"
        % (p["haut"] - p["t_w"] + p["rb"] - p["spk_z"] - p["grille_od"] / 2, p["btn_z"] - p["plunger_d"] / 2,
           p["larg"] - p["t_w"] + p["rb"] - (p["x_c"] + p["screw_dx"] + 4)),
        "Rallonge du bouton : Ø %.1f x %.1f mm, carré %.2f sur %.0f mm (haut du carré à %.1f mm du PCB, à mesurer)"
        % (p["plunger_d"], p["ext_len"], p["stem_s"] + 2 * p["sock_fit"], p["sock_d"], p["stem_h"]),
    ] + debit(p)
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += check(bodies, comps) or ["Aucune collision détectée"]
    low = [n for n, (sh, _, k) in comps.items() if k in ("Visserie", "Visserie_facade") and sh.BoundBox.ZMin < -0.01]
    report += ["VIS QUI DÉPASSENT DESSOUS : " + ", ".join(low)] if low else ["Aucune vis ne dépasse sous le boîtier"]
    return doc, p, bodies, comps, report


doc, p, bodies, comps, report = build()
for line in report:
    App.Console.PrintMessage(line + "\n")
if App.GuiUp:
    import FreeCADGui as Gui
    wood_c, dib_c = (0.80, 0.62, 0.38), (0.13, 0.13, 0.14)
    for o in doc.Objects:
        if hasattr(o, "Couleur") and o.ViewObject:
            o.ViewObject.ShapeColor = o.Couleur[:3]
        if o.TypeId in ("Sketcher::SketchObject", "PartDesign::Plane") and o.ViewObject:
            o.ViewObject.Visibility = False
    for b in bodies:
        b.ViewObject.ShapeColor = wood_c if b.Name in ("Dessus", "Dessous", "Cote_G", "Cote_D") else dib_c
    doc.saveAs(os.path.join(out_dir(), "radio_reveil_tuner.FCStd"))
    Gui.activeDocument().activeView().viewIsometric()
    Gui.SendMsgToActiveView("ViewFit")
else:
    export(doc, p, bodies)
