# -*- coding: utf-8 -*-
"""
Version basse du « Tuner 1975 » : saignées de la planche du bas en teck de 18 mm, sortie audio de la carte,
nappe de l'ESP32 et fils (14/12/2026). Importé par compact.py, qui l'appelle pendant la construction.

Les fils et la nappe sont des pièces non paramétriques (Part::Feature) : leurs extrémités sont lues sur
les pièces du modèle (borniers du shield, de l'IRM-30 et de l'ampli, amorces du convertisseur et du
porte-fusible, cosses de l'embase C8 et du haut-parleur), leur trajet passe par des points choisis
dans les espaces libres. Ils sont rangés dans le conteneur « Cablage » ; compact.py contrôle qu'ils
ne traversent ni le bois, ni les panneaux, ni d'autres pièces que celles qu'ils relient.
"""
import math

WIRE_D = 2.2          # fil souple 1 mm² (AWG 18) isolé, Ø extérieur courant
COLORS = {"rouge": (0.80, 0.10, 0.10), "noir": (0.08, 0.08, 0.08), "jaune": (0.90, 0.78, 0.10),
          "marron": (0.45, 0.25, 0.10), "bleu": (0.10, 0.30, 0.80), "gris": (0.62, 0.62, 0.64),
          "blanc": (0.93, 0.93, 0.92), "orange": (0.95, 0.50, 0.10)}


def cut_grooves(base, doc, p):
    """Trois saignées débouchantes dans le dessus de la planche du bas (pas de découpe sélective), de t_bh de
    profondeur : le bois revient à Z t_b, le niveau de la planche de 12 mm sous lequel les pièces fixées aux
    panneaux ont été placées. Sur toute la largeur, avant : du chant avant à sg_av (bas de la carte, capuchon
    du bouton, câble audio) ; arrière : de sg_ar au chant arrière (ampli, convertisseur, embase C8). Dans la
    profondeur, de l'une à l'autre : sg_ev_w de large sur l'axe du tube de l'évent, couché sur 76 mm. Poches
    traversantes esquissées dans les plans YZ et XZ de la planche, cotées par Params."""
    import Sketcher  # noqa: F401  (chargé pour les contraintes de l'esquisse)
    body = doc.getObject("Dessous")
    yz = base.radio_lib.origin(body, "YZ_Plane")
    z0, z1 = p["t_b"], p["t_b"] + p["t_bh"] + 1
    edge = p["rec"] + p["t_d"]
    for name, y0, y1, e0, e1 in (
            ("Saignee_avant", edge - 1, p["sg_av"], "Params.rec + Params.t_d - 1", "Params.sg_av"),
            ("Saignee_arriere", p["sg_ar"], p["Dw"] - edge + 1, "Params.sg_ar", "Params.Dw - Params.rec - Params.t_d + 1")):
        s = base.radio_lib.Sk(body, "Esq_" + name, yz)
        s.rect2(y0, z0, y1, z1, e0, "Params.t_b", e1, "Params.t_b + Params.t_bh + 1")
        base.radio_lib.pocket(body, name, s.sk, through=True)
    xz = base.radio_lib.origin(body, "XZ_Plane")
    s = base.radio_lib.Sk(body, "Esq_Saignee_event", xz)
    x0, x1 = p["port_x"] - p["sg_ev_w"] / 2, p["port_x"] + p["sg_ev_w"] / 2
    s.rect2(x0, z0, x1, z1, "Params.port_x - Params.sg_ev_w / 2", "Params.t_b", "Params.port_x + Params.sg_ev_w / 2", "Params.t_b + Params.t_bh + 1")
    base.radio_lib.pocket(body, "Saignee_event", s.sk, through=True)
    return body


# ---------------------------------------------------------------------------------------------
# Géométrie des câbles
# ---------------------------------------------------------------------------------------------
def _shape(doc, name):
    """Forme d'un objet du modèle en repère global."""
    o = doc.getObject(name)
    if o is None:
        raise KeyError("Câblage : pièce %s absente du modèle" % name)
    s = o.Shape.copy()
    s.Placement = o.getGlobalPlacement()
    return s


def wire_solid(points, d=WIRE_D):
    """Fil rond de Ø d le long d'une ligne brisée, coins arrondis (makePipeShell, transition ronde).
    Le premier et le dernier point sont les extrémités : la section y est perpendiculaire au segment."""
    import Part
    from FreeCAD import Vector as V
    pts = [V(*q) for q in points]
    path = Part.makePolygon(pts)
    t = (pts[1] - pts[0]).normalize()
    circle = Part.Wire(Part.makeCircle(d / 2, pts[0], t))
    pipe = path.makePipeShell([circle], True, False, 2)
    if not pipe.isValid() or pipe.Volume <= 0:
        raise RuntimeError("Câblage : fil invalide le long de %s" % points)
    return pipe


def _length(points):
    return sum(math.dist(a, b) for a, b in zip(points, points[1:]))


def ribbon_solids(points, w0, w1, t0=None, t1=None, width=17.8, thick=0.9, stripe=1.27, n=80):
    """Nappe plate le long d'une courbe lisse passant par points : section width x thick, la largeur
    tournant progressivement de la direction w0 (départ) à w1 (arrivée). Renvoie (nappe, liseré du
    fil 1, longueur). Le fil 1 (liseré rouge) est du côté -w de la section. t0, t1 : directions imposées
    au départ et à l'arrivée (la nappe sort d'équerre du dos des fiches)."""
    import Part
    from FreeCAD import Vector as V
    curve = Part.BSplineCurve()
    pts = [V(*q) for q in points]
    if t0 is not None and t1 is not None:
        k = (pts[1] - pts[0]).Length                     # tangente à l'échelle du premier pas : pas de boucle au bout
        curve.interpolate(Points=pts, InitialTangent=V(*t0).normalize() * k, FinalTangent=V(*t1).normalize() * k, Scale=False)
    else:
        curve.interpolate(pts)
    L = curve.length()
    import FreeCAD as App
    # Repère transporté le long de la courbe (sans rotation parasite), puis torsion répartie régulièrement
    # pour que la largeur arrive dans la direction w1 : pas de retournement quand la courbe tourne.
    us = [curve.parameterAtDistance(L * i / n, curve.FirstParameter) for i in range(n + 1)]
    P = [curve.value(u) for u in us]
    T = [curve.tangent(u)[0].normalize() for u in us]
    w = V(*w0)
    W = [(w - T[0] * w.dot(T[0])).normalize()]
    for i in range(1, n + 1):
        w = W[-1] - T[i] * W[-1].dot(T[i])
        W.append(w.normalize())
    goal = V(*w1)
    goal = (goal - T[-1] * goal.dot(T[-1])).normalize()
    phi = math.degrees(math.atan2(W[-1].cross(goal).dot(T[-1]), W[-1].dot(goal)))
    sections, edge = [], []
    for i in range(n + 1):
        p, t = P[i], T[i]
        w = App.Rotation(t, phi * i / n).multVec(W[i]).normalize()
        nrm = t.cross(w).normalize()

        def rect(c0, c1):
            q = [p + w * c0 + nrm * (-thick / 2), p + w * c1 + nrm * (-thick / 2), p + w * c1 + nrm * (thick / 2), p + w * c0 + nrm * (thick / 2)]
            return Part.makePolygon(q + [q[0]])
        sections.append(rect(-width / 2 + stripe, width / 2))
        edge.append(rect(-width / 2, -width / 2 + stripe))
    band = Part.makeLoft(sections, True, True)          # surfaces réglées entre sections : pas d'oscillation du lissage
    red = Part.makeLoft(edge, True, True)
    for sol in (band, red):
        if sol.Volume < 0:                                # loft orienté à l'envers : solide retourné
            sol.reverse()
    return band, red, L


def idc_socket(center, along, across, mating, header=None):
    """Fiche HE10 femelle 2 x 7 (connecteur à sertir) : corps 23 x 8,8 mm, 9,5 mm de haut dans le sens
    d'enfichage ; center = milieu de la face d'appui (côté embase), mating = direction de l'embase vers
    la nappe. Le volume de l'embase (header) est retiré du corps : la fiche l'entoure sans la traverser."""
    import Part
    from FreeCAD import Vector as V
    c, u, v, m = V(*center), V(*along).normalize(), V(*across).normalize(), V(*mating).normalize()
    L, W, H = 23.0, 8.8, 9.5
    o = c - u * (L / 2) - v * (W / 2)
    pts = [o, o + u * L, o + u * L + v * W, o + v * W]
    face = Part.Face(Part.makePolygon(pts + [pts[0]]))
    body = face.extrude(m * H)
    return body.cut(header) if header is not None else body


def build_cabling(base, doc, p):
    """Câble audio soudé sur la sortie CN11 de la carte, nappe HE10 du shield à l'ESP32, fils 12 V / 5 V des
    borniers du shield, fils du haut-parleur et câblage secteur. Conteneur « Cablage » dans « Composants »,
    un sous-conteneur par liaison, qui porte les pièces qu'il relie (propriété Relie, noms du modèle).
    Couloirs : les fils partent vers le bas des borniers du shield, chaque paire dans son couloir en Y
    (J4 à Y +0, J2 à +5,6, J1 à +11,6 derrière les entrées) et en Z ; J1 et J2 passent sous l'ESP32, J3 à sa
    droite, J4 devant le tube de l'évent et sous l'aimant du HP. Au-dessus du bois plein de la planche du bas (entre
    les saignées), les fils passent à 0,5 mm au moins au-dessus du bois. Renvoie {liaison: longueur en mm}."""
    import Part
    from FreeCAD import Vector as V
    feat = base.feat
    top = base.container(doc, None, "Cablage", base.at(0, 0, 0), {})
    doc.getObject("Composants").addObject(top)
    lengths = {}

    def link(name, pieces, note):
        part = base.container(doc, top, name, base.at(0, 0, 0), {})
        part.addProperty("App::PropertyStringList", "Relie").Relie = pieces
        part.addProperty("App::PropertyString", "Note").Note = note
        return part

    def wire(part, name, pts, color, d=WIRE_D):
        feat(doc, part, name, wire_solid(pts, d), COLORS[color])
        lengths[name] = round(_length(pts))

    # --- Sortie CN11 (verte) de la carte : câble blindé soudé directement sur la prise (pas de fiche : une fiche
    # coudée descendrait jusqu'au bas des panneaux), dans la saignée avant derrière la carte, puis le long du côté
    # gauche, au-dessus du bois plein, jusqu'à l'entrée de l'ampli. ---
    board = next(o for o in doc.Objects if o.Label.startswith("MB1248"))
    x, d_a = p["cn11_x"], 3.5
    y = p["sg_av"] - d_a / 2 - 1.25                       # couloir derrière la carte, dans la saignée avant
    jack = link("Cable_audio", [board.Name, "Ampli_PCB"],
                "Câble blindé Ø3,5 soudé sur les broches de la sortie verte CN11 (pas de fiche), dans la saignée avant derrière la carte, "
                "puis le long du côté gauche jusqu'à l'entrée de l'ampli. Position de CN11 et entrée de l'ampli supposées : à relever")
    amp = _shape(doc, "Ampli_PCB").BoundBox
    ent = Part.makeBox(4.5, 8.0, 8.0, V(amp.XMin + 0.3, amp.YMin - 8.0, amp.ZMin + 15))
    feat(doc, jack, "Entree_ampli_supposee", ent, COLORS["blanc"])
    xl = p["t_w"] + 4                                     # le long du côté gauche
    zf = p["t_b"] + d_a / 2 + 0.5                         # au fond de la saignée avant
    zn = p["t_b"] + p["t_bh"] + d_a / 2 + 0.5             # au-dessus du bois plein de la planche du bas
    eb = ent.BoundBox
    pts = [(x, y, zf), (xl, y, zf), (xl, y, zn), (xl, eb.Center.y, zn), (xl, eb.Center.y, eb.Center.z),   # part au droit de CN11
           (eb.XMin, eb.Center.y, eb.Center.z)]
    wire(jack, "Cable_audio_blinde", pts, "noir", d_a)

    # --- Nappe HE10 : embase J5 du shield -> barrette 2 x 7 de l'Audio Kit. ---------------------------------
    j5, kit = _shape(doc, "Shield_embase_nappe"), _shape(doc, "ESP_GPIO")
    jb, kb = j5.BoundBox, kit.BoundBox
    nap = link("Nappe_ESP32", ["Shield_embase_nappe", "ESP_GPIO"],
               "Nappe 14 fils au pas de 1,27 mm, fiches HE10 femelles serties ; fil 1 (liseré rouge) sur la broche 1 : 3V3 du coin de l'Audio Kit")
    seat_j5 = jb.YMax - 8.0                              # la fiche entre de 8 mm dans le carénage de J5
    feat(doc, nap, "Fiche_HE10_shield", idc_socket((jb.Center.x, seat_j5, jb.Center.z), (0, 0, 1), (1, 0, 0), (0, 1, 0), j5), (0.15, 0.15, 0.16))
    seat_kit = kb.YMax - 2.5                             # posée sur le plastique de la barrette (2,5 mm)
    feat(doc, nap, "Fiche_HE10_ESP32", idc_socket((kb.Center.x, seat_kit, kb.Center.z), (1, 0, 0), (0, 0, 1), (0, -1, 0), kit), (0.15, 0.15, 0.16))
    a = (jb.Center.x, seat_j5 + 9.5, jb.Center.z)                    # dos de la fiche du shield
    b = (kb.Center.x, seat_kit - 9.5, kb.Center.z)                   # dos de la fiche de l'ESP32
    path = [a, (a[0], a[1] + 4, a[2]), (a[0], a[1] + 8, a[2]), (a[0] - 7, a[1] + 13, a[2] - 9), (a[0] - 18, a[1] + 15, a[2] - 15),
            (a[0] - 30, a[1] + 16, a[2] - 9), (a[0] - 34, a[1] + 17, a[2] + 5), (a[0] - 29, a[1] + 18, a[2] + 19), (b[0] - 14, b[1] - 12, b[2] - 3),
            (b[0] - 4, b[1] - 9, b[2]), (b[0], b[1] - 8, b[2]), (b[0], b[1] - 4, b[2]), b]      # sorties droites de 8 mm aux deux fiches
    band, red, L = ribbon_solids(path, (0, 0, 1), (-1, 0, 0), (0, 1, 0), (0, 1, 0))
    feat(doc, nap, "Nappe_14_fils", band, COLORS["gris"])
    feat(doc, nap, "Nappe_fil1", red, COLORS["rouge"])
    lengths["Nappe_14_fils"] = round(L + 2 * 9.5)

    # --- Borniers du shield. De gauche à droite dans le boîtier : J4, J2, J1, J3 ; « + » du côté des X croissants.
    blocks = sorted(_shape(doc, "Shield_borniers").Solids, key=lambda s: s.BoundBox.Center.x)
    if len(blocks) != 4:
        raise RuntimeError("Câblage : quatre borniers attendus sur le shield, %d trouvés" % len(blocks))
    sh = _shape(doc, "Shield_circuit").BoundBox
    y_in = sh.YMax + 4.6                                 # axe des entrées de fil, au-dessus du circuit

    def entries(block):
        """Entrées des fils d'un bornier (face du dessous, tournée vers le bas du shield) : (+, -)."""
        bb = block.BoundBox
        return (bb.Center.x + 2.54, y_in, bb.ZMin), (bb.Center.x - 2.54, y_in, bb.ZMin)
    J4, J2, J1, J3 = (entries(bl) for bl in blocks)

    # J1 « 12V IN » <- bornier 12 V de l'IRM-30 : couloir Y +11,6, sous l'ESP32, montée entre son entretoise et l'IRM.
    dcb = _shape(doc, "IRM30_bornier_DC").BoundBox
    l1 = link("Fils_12V_IRM", ["Shield_borniers", "IRM30_bornier_DC"], "Paire rouge/noire 1 mm² ; polarité du bornier de l'IRM à lire sur la pièce")
    for k, (e, col) in enumerate(((J1[0], "rouge"), (J1[1], "noir"))):
        xr, zr, zt = 122 - 3 * k, 31 - 3 * k, dcb.Center.z + (3 if k == 0 else -3)   # le noir monte à gauche du rouge, plus bas
        pts = [e, (e[0], e[1], zr), (e[0], e[1] + 11.6, zr), (xr, e[1] + 11.6, zr), (xr, dcb.YMin - 7, zr), (xr, dcb.YMin - 7, zt),
               (dcb.XMin - 4, dcb.YMin - 7, zt), (dcb.XMin - 4, dcb.Center.y, zt), (dcb.XMin, dcb.Center.y, zt)]
        wire(l1, "Fil_J1_%s" % col, pts, col)

    # J2 « 12V>5V » -> amorces 12 V du convertisseur (bout gauche) : couloir Y +5,6, sous l'ESP32.
    f0, f1 = _shape(doc, "DCDC_fil0").BoundBox, _shape(doc, "DCDC_fil1").BoundBox
    l2 = link("Fils_12V_convertisseur", ["Shield_borniers", "DCDC_fil0", "DCDC_fil1"], "Paire rouge/noire 1 mm², soudée et gainée sur les amorces 12 V du convertisseur")
    for k, (e, f, col) in enumerate(((J2[0], f0, "rouge"), (J2[1], f1, "noir"))):
        xr, zr = 115.5 + 3 * k, 20 + 3 * k
        xe, ye, ze = f.XMin, f.Center.y, f.Center.z
        xs = xe - 4 - 2.5 * k                              # 1,9 mm au moins du tube de l'évent
        pts = [e, (e[0], e[1], zr), (e[0], e[1] + 5.6, zr), (xr, e[1] + 5.6, zr), (xr, ye - 12, zr), (xs, ye - 6, ze), (xs, ye, ze), (xe, ye, ze)]
        wire(l2, "Fil_J2_%s" % col, pts, col)

    # J3 « 5V IN » <- amorces 5 V du convertisseur (bout droit) : à droite de l'ESP32, sous ses entretoises.
    f2, f3 = _shape(doc, "DCDC_fil2").BoundBox, _shape(doc, "DCDC_fil3").BoundBox
    l3 = link("Fils_5V_convertisseur", ["Shield_borniers", "DCDC_fil2", "DCDC_fil3"], "Paire jaune/noire 1 mm², soudée et gainée sur les amorces 5 V du convertisseur")
    for k, (e, f, col) in enumerate(((J3[0], f2, "jaune"), (J3[1], f3, "noir"))):
        xr, zr = 199 - 3 * k, 22 + 3 * k
        xe, ye, ze = f.XMax, f.Center.y, f.Center.z
        pts = [e, (e[0], e[1], zr), (e[0], e[1] + 5.6, zr), (xr, e[1] + 5.6, zr), (xr, ye - 12, zr), (xe + 5 + 3 * k, ye - 6, ze),
               (xe + 5 + 3 * k, ye, ze), (xe, ye, ze)]
        wire(l3, "Fil_J3_%s" % col, pts, col)

    # J4 « 12V AMP » -> bornier d'alimentation de l'ampli, par-dessus : devant le tube de l'évent, sous l'aimant du HP.
    ab = _shape(doc, "Ampli_bornier_alim").BoundBox
    tube = _shape(doc, "Event_tube").BoundBox
    l4 = link("Fils_12V_ampli", ["Shield_borniers", "Ampli_bornier_alim"], "Paire rouge/noire 1 mm²")
    zn = p["t_b"] + p["t_bh"] + WIRE_D / 2 + 0.5          # au-dessus du bois plein de la planche du bas
    for k, (e, col) in enumerate(((J4[0], "rouge"), (J4[1], "noir"))):
        xr, zr = tube.XMin + 1.5 - 3 * k, 16 + 3 * k      # le long du tube (Ø33 dans une collerette Ø44), côté ampli
        zo = zn + 3 * k                                   # au-dessus du bois plein de la planche du bas, entre les saignées
        xt, zh = ab.Center.x + (2.5 if k == 0 else -2.5), ab.ZMax + 16 - 3 * k   # le rouge passe au-dessus de la montée du noir
        pts = [e, (e[0], e[1], zo), (xr, e[1], zo), (xr, ab.YMin - 6, zo),
               (xr, ab.YMin - 6, zh), (xt, ab.YMin - 6, zh), (xt, ab.Center.y, zh), (xt, ab.Center.y, ab.ZMax)]
        wire(l4, "Fil_J4_%s" % col, pts, col)

    # Haut-parleur : bornier HP de l'ampli -> cosses du HP (bas du saladier), sous l'aimant.
    hb = _shape(doc, "Ampli_bornier_HP").BoundBox
    tabs = _shape(doc, "HP_bornes")
    low = [v.Point for v in tabs.Vertexes if v.Point.z < tabs.BoundBox.ZMin + 8]
    cx = tabs.BoundBox.Center.x
    groups = [[q for q in low if q.x < cx], [q for q in low if q.x >= cx]]
    lhp = link("Fils_HP", ["Ampli_bornier_HP", "HP_bornes"], "Paire rouge/noire 0,75 mm², cosses femelles de 4,8 et 2,8 mm côté HP")
    for k, (g, col) in enumerate(((groups[0], "rouge"), (groups[1], "noir"))):
        q = min(g, key=lambda v: v.z)
        tip = (q.x, q.y, q.z - 0.3)
        xt = hb.Center.x + (-2.5 if k == 0 else 2.5)
        zr = 22 + 3 * k
        pts = [(xt, hb.Center.y, hb.ZMax), (xt, hb.Center.y, hb.ZMax + 4 + 3 * k), (xt, hb.YMin - 4, hb.ZMax + 4 + 3 * k), (xt, hb.YMin - 4, zr),
               (xt, tip[1] + 12, zr), (tip[0], tip[1] + 4, zr), (tip[0], tip[1], zr), tip]
        wire(lhp, "Fil_HP_%s" % col, pts, col, 2.0)

    # Secteur : embase C8 -> porte-fusible -> bornier secteur de l'IRM-30 (phase), C8 -> IRM-30 (neutre).
    c8 = _shape(doc, "C8_corps").BoundBox
    fu = [_shape(doc, "Fusible_fil%d" % i).BoundBox for i in range(2)]
    acb = _shape(doc, "IRM30_bornier_AC").BoundBox
    lac = link("Fils_secteur", ["C8_corps", "Fusible_fil0", "Fusible_fil1", "IRM30_bornier_AC"],
               "Fils 0,75 mm² 300/500 V, marron (phase, par le fusible) et bleu (neutre) ; cosses isolées de 4,8 mm sur l'embase")
    lug_l, lug_n = (c8.Center.x - 5, c8.YMin, c8.Center.z), (c8.Center.x + 5, c8.YMin, c8.Center.z)
    f0e, f1e = (fu[0].Center.x, fu[0].YMin, fu[0].Center.z), (fu[1].Center.x, fu[1].YMin, fu[1].Center.z)
    pts = [lug_l, (lug_l[0], lug_l[1] - 8, lug_l[2]), (lug_l[0], f0e[1] - 11, lug_l[2] + 4), (f0e[0], f0e[1] - 11, f0e[2]), (f0e[0], f0e[1] - 4, f0e[2]), f0e]
    wire(lac, "Fil_C8_fusible_marron", pts, "marron")
    xa = acb.XMax + 5.5
    pts = [f1e, (f1e[0], f1e[1] - 5, f1e[2]), (xa, f1e[1] - 5, acb.Center.z + 3), (xa, acb.Center.y, acb.Center.z + 3), (acb.XMax, acb.Center.y, acb.Center.z + 3)]
    wire(lac, "Fil_fusible_IRM_marron", pts, "marron")
    xn = acb.XMax + 3
    pts = [lug_n, (lug_n[0], lug_n[1] - 4, lug_n[2]), (xn, lug_n[1] - 4, lug_n[2] + 10), (xn, acb.Center.y - 6, acb.Center.z - 3),
           (xn, acb.Center.y, acb.Center.z - 3), (acb.XMax, acb.Center.y, acb.Center.z - 3)]
    wire(lac, "Fil_C8_IRM_bleu", pts, "bleu")
    return lengths


# ---------------------------------------------------------------------------------------------
# Contrôles
# ---------------------------------------------------------------------------------------------
def _gap(a, b):
    """Distance entre deux solides : écart des boîtes englobantes s'il est déjà grand (distToShape renvoie
    parfois 0 à tort sur les solides lissés), sinon distToShape."""
    ba, bb = a.BoundBox, b.BoundBox
    dx = max(ba.XMin - bb.XMax, bb.XMin - ba.XMax, 0)
    dy = max(ba.YMin - bb.YMax, bb.YMin - ba.YMax, 0)
    dz = max(ba.ZMin - bb.ZMax, bb.ZMin - ba.ZMax, 0)
    box = math.sqrt(dx * dx + dy * dy + dz * dz)
    return box if box > 10 else a.distToShape(b)[0]


def checks(doc, base, p, comps):
    """Contrôles du bois de 18 mm, des saignées, de la nappe et des fils.
    comps : base.walk_solids(Composants). Renvoie (contrôles passés, erreurs, mesures) ; les avertissements
    sont dans mesures["avertissements"]."""
    import FreeCAD as App
    import Part
    V = App.Vector
    passed, errors, warnings = [], [], []

    def require(ok, text):
        (passed if ok else errors).append(text)
    wood = {n: doc.getObject(n).Shape for n in ("Dessus", "Dessous", "Cote_G", "Cote_D")}
    panels = {n: doc.getObject(n).Shape for n in ("Facade", "Dos")}
    bot, bs, top = wood["Dessous"].BoundBox, p["t_bs"], p["t_b"] + p["t_bh"]
    # Bois : teck de 18 mm, planche du bas montée de t_bh au-dessus de t_b, dessous à fleur des panneaux.
    require(abs(bot.ZLength - 18) < .01 and abs(bot.ZMin + bs) < .01 and abs(bot.ZMax - top) < .01 and abs(p["t_w"] - 18) < .01
            and all(abs(wood[n].BoundBox.ZMin + bs) < .01 for n in ("Cote_G", "Cote_D")),
            "Bois : teck de 18 mm partout ; planche du bas de Z %g à %g, côtés jusqu'à son dessous" % (-bs, top))
    pz = min(s.BoundBox.ZMin for s in panels.values())
    require(abs(pz - p["gap"]) < .01 and abs(bs) < .01,
            "Panneaux fabriqués inchangés, à fleur du dessous du boîtier : bas à Z %g, %g mm au-dessus du dessous" % (pz, pz + bs))
    # Saignées : avant et arrière sur toute la largeur, évent dans la profondeur, fond à Z t_b ; bois plein ailleurs.
    edge = p["rec"] + p["t_d"]
    ex0, ex1 = p["port_x"] - p["sg_ev_w"] / 2, p["port_x"] + p["sg_ev_w"] / 2
    dz = top - p["t_b"]
    boxes = {"avant": (bot.XMin, bot.XMax, edge, p["sg_av"]), "arrière": (bot.XMin, bot.XMax, p["sg_ar"], p["Dw"] - edge),
             "évent": (ex0, ex1, p["sg_av"], p["sg_ar"])}

    def box(x0, x1, y0, y1, z0, h):
        return Part.makeBox(x1 - x0, y1 - y0, h, V(x0, y0, z0))
    voids = {k: box(*b, p["t_b"], dz) for k, b in boxes.items()}
    wood_in = sum(wood["Dessous"].common(v).Volume for v in voids.values())
    floor = min(wood["Dessous"].common(box(*b, p["t_b"] - 0.5, 0.4)).Volume for b in boxes.values())
    plain = [box(bot.XMin, ex0, p["sg_av"], p["sg_ar"], top - 1, 1), box(ex1, bot.XMax, p["sg_av"], p["sg_ar"], top - 1, 1)]
    solid = all(abs(wood["Dessous"].common(b).Volume - b.Volume) < .5 for b in plain)
    share = sum(v.Volume for v in voids.values()) / (bot.XLength * bot.YLength * dz)
    require(wood_in < .01 and floor > 1 and solid,
            "Saignées : %g mm de profondeur, débouchantes ; avant (Y %g à %g) et arrière (Y %g à %g) sur toute la largeur, évent dans la "
            "profondeur (X %g à %g) ; bois plein ailleurs, %g mm de bois sous les saignées, %.0f %% du dessus de la planche entaillé"
            % (dz, edge, p["sg_av"], p["sg_ar"], p["Dw"] - edge, ex0, ex1, p["t_b"] + bs, 100 * share))
    # Pièces au-dessus de la planche du bas : aucune dans le bois (l'embase C8 et la visserie comprises), jeu mesuré.
    into = ("Vis_long", "Vis_pied")                       # vis prévues dans la planche : bas des panneaux, pieds
    near_wood = [(n, sh) for n, (sh, _, k) in comps.items() if k not in ("Cablage", "Pieds") and not n.startswith(into)
                 and sh.BoundBox.intersect(App.BoundBox(bot.XMin, bot.YMin, bot.ZMin, bot.XMax, bot.YMax, top + 3))]
    hits = [n for n, sh in near_wood if sh.common(wood["Dessous"]).Volume > .01]
    clear = min(_gap(sh, wood["Dessous"]) for n, sh in near_wood) if near_wood else 99
    require(not hits and clear >= .5, "Planche du bas : les pièces fixées aux panneaux passent au-dessus du bois, %.1f mm au plus près%s"
            % (clear, "" if not hits else " — dans le bois : " + ", ".join(hits[:6])))
    # Vis du bas des panneaux et vis des pieds sous le fond des saignées.
    screws = [s for n, (s, _, _) in comps.items() if n.startswith(into)]
    gap = min(sc.distToShape(v)[0] for sc in screws for v in voids.values())
    require(gap >= .3, "Saignées : vis du bas des panneaux et vis des pieds sous leur fond (%.1f mm au plus près)" % gap)
    # Câbles : ni bois, ni panneaux, ni pièces étrangères à la liaison ; pas de câble dans un autre.
    links = [o for o in doc.getObject("Cablage").Group]
    own = {}
    for lk in links:
        for o in lk.Group:
            own[o.Name] = (lk.Name, set(lk.Relie) | {c.Name for c in lk.Group})
    bad, screw = [], []
    others = [(n, s, k) for n, (s, _, k) in comps.items() if k != "Cablage"]
    for name, (lk, allowed) in own.items():
        sh = comps[name][0]
        for wn, w in list(wood.items()) + list(panels.items()):
            v = sh.common(w).Volume
            if v > .01:
                bad.append((name, wn, v))
        for n, s, k in others:
            if n in allowed or not sh.BoundBox.intersect(s.BoundBox):
                continue
            v = sh.common(s).Volume
            if v > .01:
                (screw if name == "Fiche_HE10_ESP32" and n.startswith("Vis_ESP_pcb") else bad).append((name, n, v))
    names = sorted(own)
    touching = ("Nappe_ESP32", "Cable_audio")            # fiches, nappe et liseré, ou câble et entrée de l'ampli, se touchent par construction
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            if own[a][0] == own[b][0] and own[a][0] in touching:
                continue
            sa, sb = comps[a][0], comps[b][0]
            if sa.BoundBox.intersect(sb.BoundBox) and sa.common(sb).Volume > .01:
                bad.append((a, b, sa.common(sb).Volume))
    require(not bad, "Câblage : aucun câble dans le bois, les panneaux ou une pièce qu'il ne relie pas, aucun câble dans un autre"
            + ("" if not bad else " — " + " ; ".join("%s / %s : %.1f mm3" % t for t in bad[:8])))
    if screw:
        warnings.append("Nappe : la fiche HE10 posée sur la barrette de l'Audio Kit touche la tête de la vis M3 du coin voisin (%.1f mm3 "
                        "en commun dans le modèle ; barrette relevée sur photo à 0,5 mm près, fiche de 23 mm supposée). À essayer avant "
                        "de serrer : au besoin, une vis M2,5 (tête Ø4,5) dans ce coin." % sum(v for _, _, v in screw))
    # Secteur à distance de la basse tension.
    mains = [comps[n][0] for n in own if own[n][0] == "Fils_secteur"]
    selv = [comps[n][0] for n in own if own[n][0] != "Fils_secteur"] + [s for n, s, k in others if k == "ESP32_Audio_Kit"]
    d_mains = min(_gap(a, b) for a in mains for b in selv)
    require(d_mains >= 6, "Secteur : fils de phase et de neutre à 6 mm au moins des fils basse tension et de l'ESP32 (%.1f mm)" % d_mains)
    # Nappe : fil 1 (liseré rouge) sur la broche 1 aux deux bouts.
    red = comps["Nappe_fil1"][0]
    j5, kit = comps["Shield_embase_nappe"][0].BoundBox, comps["ESP_GPIO"][0].BoundBox
    pin1_j5 = V(j5.Center.x, j5.YMax, j5.ZMin + 5)       # broche 1 de J5 : en bas du carénage
    pin1_kit = V(kit.XMax - 1.27, kit.YMin, kit.Center.z)  # broche 1 de l'Audio Kit : 3V3 du coin, côté trou de fixation
    d1, d2 = red.distToShape(Part.Vertex(pin1_j5))[0], red.distToShape(Part.Vertex(pin1_kit))[0]
    far1 = red.distToShape(Part.Vertex(V(j5.Center.x, j5.YMax, j5.ZMax - 5)))[0]
    require(d1 < far1 and d2 < 13, "Nappe : liseré rouge (fil 1) du côté de la broche 1 de J5 (bas) et du 3V3 du coin de l'Audio Kit")
    measures = {"planche_du_bas_mm": round(bot.ZLength, 2), "hauteur_boitier_mm": round(p["haut"] + bs, 1),
                "saignees_mm": {k: {"x": [round(b[0], 2), round(b[1], 2)], "y": [round(b[2], 2), round(b[3], 2)], "fond_z": p["t_b"],
                                    "profondeur": dz} for k, b in boxes.items()},
                "part_du_dessus_entaillee": round(share, 3), "bois_enleve_cm3": round(sum(v.Volume for v in voids.values()) / 1000, 1),
                "pieces_au_bois_mm": round(clear, 2), "vis_aux_saignees_mm": round(gap, 2),
                "secteur_a_la_basse_tension_mm": round(d_mains, 2), "avertissements": warnings}
    return passed, errors, measures
