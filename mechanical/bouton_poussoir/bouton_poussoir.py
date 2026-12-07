"""Bouton d'appui du radio-réveil Tuner 1975 : pièce imprimée en 3D (JLC3DP), posée sur le poussoir
du bouton B1 de la Discovery et visible dans l'ouverture Ø11,5 de la façade.

Lancement (Python de FreeCAD) :
    /Applications/FreeCAD.app/Contents/Resources/bin/python mechanical/bouton_poussoir/bouton_poussoir.py [--out dossier]

Écrit bouton_poussoir.FCStd, .step (fichier envoyé à JLC3DP), .stl et coupe_bouton_poussoir.png.

Cotes données par l'utilisateur le 07/12/2026 : poussoir de B1 Ø4,5 ; son dessus est 2,5 mm sous la
face avant de la façade ; le bouton dépasse de 1 mm devant la façade. Façade : circuit imprimé de
1,6 mm, ouverture Ø11,5.

Principe : une seule pièce de révolution.
  - une tête qui traverse l'ouverture de la façade avec du jeu : elle ne frotte pas ;
  - une collerette plus large que l'ouverture, derrière la façade : la pièce ne peut pas sortir par
    l'avant. Au repos la collerette ne touche PAS le dos de la façade (flange_gap), sinon la façade
    appuierait en permanence sur le bouton ;
  - un manchon emboîté sur le poussoir : c'est lui qui centre et guide la pièce.
Montage : poser la pièce dans l'ouverture par l'arrière de la façade, puis présenter la carte.

Fabrication retenue le 07/12/2026 sur jlc3dp.com (dans le panier, non commandé) : SLA, résine 9600 blanche,
ponçage courant, sans peinture ni filetage, 1 pièce, 0,32 $ en 3 jours. Le bouton reste blanc, choix de
l'utilisateur : JLC3DP n'a pas de résine rouge, le rouge n'existait qu'en peinture sur la pièce blanche.

Le dessin est paramétrique : feuille Params, une esquisse cotée par des expressions, une révolution.
Repère de la pièce : axe Z = axe du bouton, z = 0 au bas du manchon, z croissant vers l'avant.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.append('/Applications/FreeCAD.app/Contents/Resources/lib')
import FreeCAD as App
import Part
from FreeCAD import Vector as V
from radio_lib import Sk, origin

PARAMS = [
    ("# Relevés et pièces voisines", None, ""),
    ("t_d", "1.6", "épaisseur de la façade : circuit imprimé FR4 de 1,6 mm"),
    ("hole_d", "11.5", "ouverture de la façade devant B1, Ø donné par l'utilisateur le 06/12/2026"),
    ("btn_d", "4.5", "Ø du poussoir de B1, relevé utilisateur du 07/12/2026 (4,63 dans le modèle SolidWorks)"),
    ("btn_depth", "2.5", "dessus du poussoir sous la face avant de la façade, relevé utilisateur du 07/12/2026 (3,11 dans le modèle)"),
    ("btn_len", "6", "longueur libre du poussoir au-dessus du corps 6 x 6 de l'interrupteur (6,5 environ dans le modèle) [À MESURER]"),
    ("btn_travel", "0.25", "course d'un interrupteur tactile 6 x 6, valeur courante [NON MESURÉE]"),
    ("b2_dist", "12.33", "entraxe B1 - bouton de reset B2, lu dans le modèle de la carte"),
    ("# Bouton d'appui", None, ""),
    ("proud", "1", "saillie devant la façade, choix de l'utilisateur du 07/12/2026"),
    ("head_d", "10.8", "Ø de la tête : 0,35 mm de jeu radial dans l'ouverture"),
    ("top_r", "0.6", "arrondi de l'arête du dessus"),
    ("flange_d", "14", "Ø de la collerette derrière la façade"),
    ("flange_t", "1.5", "épaisseur de la collerette : JLC3DP demande des parois de plus de 1,2 mm"),
    ("flange_gap", "0.8", "au repos, vide entre le dos de la façade et la collerette : réserve pour les tolérances"),
    ("sock_clear", "0.3", "jeu au Ø du logement sur le poussoir"),
    ("sock_depth", "3", "profondeur du logement : longueur de guidage sur le poussoir"),
    ("sock_ch", "0.4", "chanfrein d'entrée du logement"),
    ("sleeve_d", "7.6", "Ø extérieur du manchon"),
    ("# Valeurs déduites", None, ""),
    ("sock_d", "=btn_d + sock_clear", "Ø du logement"),
    ("z_floor", "=sock_depth", "fond du logement : il repose sur le dessus du poussoir"),
    ("z_ft", "=sock_depth + btn_depth - t_d - flange_gap", "dessus de la collerette"),
    ("z_fb", "=z_ft - flange_t", "dessous de la collerette"),
    ("z_top", "=sock_depth + btn_depth + proud", "dessus du bouton = hauteur totale de la pièce"),
]


def make_params(doc):
    ss = doc.addObject("Spreadsheet::Sheet", "Params")
    ss.set("A1", "Paramètre"); ss.set("B1", "Valeur"); ss.set("C1", "Commentaire")
    for row, (alias, value, comment) in enumerate(PARAMS, start=2):
        ss.set("A%d" % row, alias)
        if value is not None:
            ss.set("B%d" % row, value); ss.setAlias("B%d" % row, alias); ss.set("C%d" % row, comment)
    ss.setColumnWidth("A", 150); ss.setColumnWidth("C", 520)
    doc.recompute()
    return {alias: float(ss.get(alias)) for alias, value, _ in PARAMS if value is not None}


def build_body(doc, p):
    """Demi-profil dans le plan XZ (x = rayon, y de l'esquisse = z de la pièce), puis révolution."""
    body = doc.addObject("PartDesign::Body", "Bouton_appui")
    s = Sk(body, "Esq_profil", origin(body, "XZ_Plane"))
    r_head, r_fl, r_sl, r_so = p["head_d"] / 2, p["flange_d"] / 2, p["sleeve_d"] / 2, p["sock_d"] / 2
    P = lambda e: "Params." + e
    # Sommets (rayon, z) et leurs expressions ; None = sur l'axe.
    pts = [
        ((0, p["z_top"]), (None, P("z_top"))),                                             # 0 axe, dessus
        ((r_head - p["top_r"], p["z_top"]), (P("head_d / 2 - Params.top_r"), P("z_top"))),  # 1 début de l'arrondi
        ((r_head, p["z_top"] - p["top_r"]), (P("head_d / 2"), P("z_top - Params.top_r"))),  # 2 fin de l'arrondi
        ((r_head, p["z_ft"]), (P("head_d / 2"), P("z_ft"))),                               # 3 pied de la tête
        ((r_fl, p["z_ft"]), (P("flange_d / 2"), P("z_ft"))),                               # 4 collerette, dessus
        ((r_fl, p["z_fb"]), (P("flange_d / 2"), P("z_fb"))),                               # 5 collerette, dessous
        ((r_sl, p["z_fb"]), (P("sleeve_d / 2"), P("z_fb"))),                               # 6 haut du manchon
        ((r_sl, 0), (P("sleeve_d / 2"), None)),                                            # 7 bas du manchon
        ((r_so + p["sock_ch"], 0), (P("sock_d / 2 + Params.sock_ch"), None)),              # 8 chanfrein d'entrée
        ((r_so, p["sock_ch"]), (P("sock_d / 2"), P("sock_ch"))),                           # 9
        ((r_so, p["z_floor"]), (P("sock_d / 2"), P("z_floor"))),                           # 10 fond du logement
        ((0, p["z_floor"]), (None, P("z_floor"))),                                         # 11 axe, fond
    ]
    n = len(pts)
    lines = {}
    for i in range(n):
        if i == 1:
            continue                                                                       # 1 -> 2 : l'arrondi
        j = (i + 1) % n
        lines[i] = s.line(pts[i][0], pts[j][0])
        s.place(lines[i], 1, *pts[i][0], *pts[i][1])
    s.place(lines[0], 2, *pts[1][0], *pts[1][1])
    for i in range(n):
        if i not in (0, 1):
            s.c("Coincident", lines[i], 2, lines[(i + 1) % n], 1)
    # Arrondi du dessus : arc de centre (r_head - top_r, z_top - top_r), parcouru du point 2 au point 1.
    c = (r_head - p["top_r"], p["z_top"] - p["top_r"])
    import math
    arc = s.sk.addGeometry(Part.ArcOfCircle(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), p["top_r"]), 0, math.pi / 2))
    s.c("Coincident", arc, 1, lines[2], 1)
    s.c("Coincident", arc, 2, lines[0], 2)
    s.dim("Radius", (arc,), p["top_r"], P("top_r"))
    doc.recompute()
    if s.sk.solve() != 0:
        raise ValueError("Esquisse du profil : %d degré(s) de liberté restant(s) ou conflit" % s.sk.solve())
    rev = body.newObject("PartDesign::Revolution", "Revolution")
    rev.Profile = s.sk
    rev.ReferenceAxis = (s.sk, ["V_Axis"])
    rev.Angle = 360
    body.addProperty("App::PropertyColor", "Couleur", "Radio").Couleur = (0.93, 0.93, 0.90)
    body.addProperty("App::PropertyString", "Fidelite").Fidelite = (
        "Pièce à imprimer. Ø et hauteur du poussoir de B1 relevés par l'utilisateur le 07/12/2026 ; longueur libre "
        "du poussoir et course de l'interrupteur non mesurées")
    doc.recompute()
    return body, s.sk


def check(body, sketch, p):
    """Contrôles de la pièce et de son montage. Retourne (mesures, erreurs)."""
    sh = body.Shape
    bb = sh.BoundBox
    radial = (p["hole_d"] - p["head_d"]) / 2
    m = {
        "hauteur_totale_mm": round(bb.ZLength, 3),
        "diametre_maxi_mm": round(bb.XLength, 3),
        "volume_mm3": round(sh.Volume, 1),
        "jeu_radial_dans_l_ouverture_mm": round(radial, 3),
        "recouvrement_collerette_tete_centree_mm": round((p["flange_d"] - p["hole_d"]) / 2, 3),
        "recouvrement_collerette_tete_contre_le_bord_mm": round((p["flange_d"] - p["hole_d"]) / 2 - radial, 3),
        "vide_facade_collerette_au_repos_mm": p["flange_gap"],
        "saillie_au_repos_mm": p["proud"],
        "saillie_bouton_enfonce_mm": round(p["proud"] - p["btn_travel"], 3),
        "guidage_restant_piece_tiree_vers_l_avant_mm": round(p["sock_depth"] - p["flange_gap"], 3),
        "jeu_radial_sur_le_poussoir_mm": round(p["sock_clear"] / 2, 3),
        "manchon_au_dessus_du_corps_de_l_interrupteur_mm": round(p["btn_len"] - p["sock_depth"], 3),
        "collerette_au_poussoir_de_B2_mm": round(p["b2_dist"] - p["flange_d"] / 2 - 4.63 / 2, 3),
        "paroi_du_manchon_mm": round((p["sleeve_d"] - p["sock_d"]) / 2, 3),
        "matiere_au_dessus_du_poussoir_mm": round(p["z_top"] - p["z_floor"], 3),
    }
    rules = [
        ("solide unique, fermé et valide", sh.isValid() and len(sh.Solids) == 1 and sh.Volume > 0),
        ("esquisse entièrement contrainte", sketch.solve() == 0),
        ("hauteur totale = logement + retrait du poussoir + saillie", abs(bb.ZLength - (p["sock_depth"] + p["btn_depth"] + p["proud"])) < 1e-6),
        ("la tête passe dans l'ouverture avec 0,3 mm de jeu radial au moins", radial >= 0.3),
        ("la collerette ne passe pas par l'ouverture, même tête contre le bord (0,8 mm au moins)", m["recouvrement_collerette_tete_contre_le_bord_mm"] >= 0.8),
        ("au repos, la façade n'appuie pas sur le bouton (0,5 mm de réserve au moins)", p["flange_gap"] >= 0.5),
        ("bouton enfoncé, il dépasse encore de la façade", m["saillie_bouton_enfonce_mm"] > 0),
        ("pièce tirée vers l'avant, le poussoir reste dans son logement (1,5 mm au moins)", m["guidage_restant_piece_tiree_vers_l_avant_mm"] >= 1.5),
        ("le fond du logement est au-dessus du dessous de la collerette (la tête n'est pas creuse)", p["z_floor"] >= p["z_fb"]),
        ("le manchon reste à 2 mm au moins du corps de l'interrupteur", m["manchon_au_dessus_du_corps_de_l_interrupteur_mm"] >= 2),
        ("la collerette reste à 1 mm au moins du poussoir de B2", m["collerette_au_poussoir_de_B2_mm"] >= 1),
        ("parois de plus de 1,2 mm, la règle de JLC3DP (collerette, manchon)", min(p["flange_t"], m["paroi_du_manchon_mm"]) > 1.2),
        ("le logement est plus large que le poussoir", p["sock_d"] > p["btn_d"]),
    ]
    return m, [name for name, ok in rules if not ok], [name for name, _ in rules]


def section_png(path, p):
    """Coupe de montage cotée : façade, bouton d'appui, poussoir et corps de B1."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from matplotlib.patches import Polygon, Rectangle
    z0 = -(p["btn_depth"] + p["sock_depth"])            # passage au repère façade : z = 0 sur la face avant
    r_head, r_fl, r_sl, r_so, tr = p["head_d"] / 2, p["flange_d"] / 2, p["sleeve_d"] / 2, p["sock_d"] / 2, p["top_r"]
    import math
    arc = [(r_head - tr + tr * math.sin(a), p["z_top"] - tr + tr * math.cos(a)) for a in [i * math.pi / 24 for i in range(13)]]
    half = [(0, p["z_top"])] + arc + [(r_head, p["z_ft"]), (r_fl, p["z_ft"]), (r_fl, p["z_fb"]), (r_sl, p["z_fb"]), (r_sl, 0),
                                      (r_so + p["sock_ch"], 0), (r_so, p["sock_ch"]), (r_so, p["z_floor"]), (0, p["z_floor"])]
    fig, ax = plt.subplots(figsize=(13, 5.2), dpi=170)
    fs = 9
    body_top = -p["btn_depth"] - p["btn_len"]
    blk = 6.5                                            # largeur dessinée de la façade de chaque côté
    x_l, x_r = -p["hole_d"] / 2 - blk - 1.3, p["hole_d"] / 2 + blk + 4.2
    for sgn in (1, -1):
        ax.add_patch(Polygon([(sgn * x, z + z0) for x, z in half], closed=True, facecolor="#e6e3da", edgecolor="#55524a", linewidth=1.2))
        ax.add_patch(Rectangle((sgn * p["hole_d"] / 2, -p["t_d"]), sgn * blk, p["t_d"], facecolor="#1c1c1f", edgecolor="black"))
    ax.add_patch(Rectangle((-p["btn_d"] / 2, body_top), p["btn_d"], p["btn_len"], facecolor="#2a56c6", edgecolor="#12285e"))
    ax.add_patch(Rectangle((-3, body_top - 2.2), 6, 2.2, facecolor="#555a60", edgecolor="black"))
    ax.plot([0, 0], [body_top - 2.5, p["proud"] + 0.35], color="#999", linewidth=0.7, linestyle=(0, (8, 3, 2, 3)))
    fr = lambda v: ("%g" % round(v, 2)).replace(".", ",")
    arrow = dict(arrowstyle="<->", color="#222", linewidth=0.9, shrinkA=0, shrinkB=0)

    def dim_v(x, za, zb, text, side=1):
        ax.annotate("", xy=(x, za), xytext=(x, zb), arrowprops=arrow)
        ax.text(x + side * 0.35, (za + zb) / 2, text, fontsize=fs, va="center", ha="left" if side > 0 else "right")

    def ext(z, xa, xb):
        ax.plot([xa, xb], [z, z], color="#222", linewidth=0.5, linestyle=":")

    def callout(text, tip, pos, ha="left"):
        ax.annotate(text, xy=tip, xytext=pos, fontsize=fs, va="center", ha=ha,
                    arrowprops=dict(arrowstyle="-|>", color="#222", linewidth=0.8, shrinkA=2, shrinkB=0))

    # Dessus : Ø de la tête.
    zt = p["proud"] + 0.75
    ax.annotate("", xy=(-r_head, zt), xytext=(r_head, zt), arrowprops=arrow)
    ax.text(0, zt + 0.15, "tête Ø%s, arête R%s" % (fr(p["head_d"]), fr(p["top_r"])), fontsize=fs, ha="center", va="bottom")
    for sgn in (1, -1):
        ax.plot([sgn * r_head] * 2, [p["proud"] - tr, zt + 0.1], color="#222", linewidth=0.5, linestyle=":")
    # Gauche : saillie et retrait du poussoir, cotés depuis la face avant de la façade.
    ext(p["proud"], -r_head + tr, x_l - 0.3); ext(-p["btn_depth"], -p["btn_d"] / 2, x_l - 0.3)
    dim_v(x_l, 0, p["proud"], "saillie %s devant la façade" % fr(p["proud"]), side=-1)
    dim_v(x_l, -p["btn_depth"], 0, "dessus du poussoir %s sous la face avant" % fr(p["btn_depth"]), side=-1)
    ax.text(-p["hole_d"] / 2 - blk / 2, -p["t_d"] / 2, "façade : PCB %s" % fr(p["t_d"]), fontsize=fs, color="white", ha="center", va="center")
    ax.text(p["hole_d"] / 2 + blk / 2, -p["t_d"] / 2, "ouverture Ø%s" % fr(p["hole_d"]), fontsize=fs, color="white", ha="center", va="center")
    callout("logement Ø%s, profondeur %s\npour le poussoir Ø%s" % (fr(p["sock_d"]), fr(p["sock_depth"]), fr(p["btn_d"])),
            (-r_so, z0 + p["sock_depth"] * 0.45), (x_l + 1.5, z0 + 0.4), ha="right")
    # Droite : jeux, collerette, manchon, hauteur.
    callout("jeu radial %s" % fr((p["hole_d"] - p["head_d"]) / 2), ((r_head + p["hole_d"] / 2) / 2, -0.05), (p["hole_d"] / 2 + 1.2, p["proud"] + 0.55))
    dim_v(r_fl + 1.0, p["z_ft"] + z0, -p["t_d"], "vide %s au repos" % fr(p["flange_gap"]))
    callout("collerette Ø%s, épaisseur %s" % (fr(p["flange_d"]), fr(p["flange_t"])), (r_fl, (p["z_ft"] + p["z_fb"]) / 2 + z0), (r_fl + 2.0, p["z_fb"] + z0 + 0.2))
    callout("manchon Ø%s" % fr(p["sleeve_d"]), (r_sl, z0 + 0.9), (r_fl + 2.0, z0 + 0.8))
    ext(p["proud"], r_head - tr, x_r + 0.3); ext(z0, r_sl, x_r + 0.3)
    dim_v(x_r, z0, p["z_top"] + z0, "hauteur %s" % fr(p["z_top"]))
    ax.text(p["btn_d"] / 2 + 0.6, body_top + 1.3, "poussoir de B1, Ø%s" % fr(p["btn_d"]), fontsize=fs, va="center")
    ax.text(3.6, body_top - 1.1, "corps de B1 (6 × 6)", fontsize=fs, va="center")
    ax.text(x_l - 12.5, p["proud"] + 1.6, "↑ avant du poste", fontsize=fs, color="#666", ha="left", va="center")
    ax.set_title("Bouton d'appui de B1 : coupe de montage, au repos (cotes en mm)", fontsize=11)
    ax.set_xlim(x_l - 13, x_r + 6.5); ax.set_ylim(body_top - 2.7, p["proud"] + 2.1)
    ax.set_aspect("equal"); ax.axis("off")
    fig.savefig(path, bbox_inches="tight", facecolor="white")
    plt.close(fig)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=HERE)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    doc = App.newDocument("bouton_poussoir")
    p = make_params(doc)
    body, sketch = build_body(doc, p)
    measures, errors, rules = check(body, sketch, p)
    doc.saveAs(os.path.join(args.out, "bouton_poussoir.FCStd"))
    body.Shape.exportStep(os.path.join(args.out, "bouton_poussoir.step"))
    import MeshPart
    mesh = MeshPart.meshFromShape(Shape=body.Shape, LinearDeflection=0.005, AngularDeflection=0.05, Relative=False)
    mesh.write(os.path.join(args.out, "bouton_poussoir.stl"))
    section_png(os.path.join(args.out, "coupe_bouton_poussoir.png"), p)
    print(json.dumps({"mesures": measures, "regles": len(rules), "erreurs": errors, "facettes_stl": mesh.CountFacets}, indent=2, ensure_ascii=False))
    if errors:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
