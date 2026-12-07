# -*- coding: utf-8 -*-
"""
Variante basse du boîtier « Tuner 1975 » : une proposition, à supprimer si elle n'est pas retenue.

Ce dossier contient toute la variante et rien d'autre ne la référence. Elle ne modifie aucun fichier
de mechanical/ : ce script importe la macro de base (../radio_reveil_tuner.py), remplace des valeurs
de la feuille Params (OVERRIDES ci-dessous), couche le convertisseur 5 V et construit un autre
document FreeCAD. Pour revenir en arrière, supprimer le dossier mechanical/variante_compacte.

But : gagner en hauteur (159 -> 129 mm). Profondeur (122 mm) et largeur (260,5 mm) inchangées.

Ce qui ne change pas : l'assemblage (U en chêne de 18 mm, planche du bas, feuillures, panneaux Dibond
vissés), la visserie, les pièces achetées, et le panneau qui porte chaque élément.

Ce qui change :
  - au dos, l'ESP32 passe sur des entretoises de 35 mm et enjambe l'alimentation IRM-30 et le
    convertisseur 5 V couché (empilement à nouveau admis par l'utilisateur le 06/12/2026) ;
  - en façade, le bouton de panneau est supprimé (demande de l'utilisateur du 06/12/2026) : la
    façade est percée à Ø11,5 devant le bouton B1 de la carte, qui reçoit un capuchon rouge.

Lancement, depuis la racine du dépôt, avec le Python de FreeCAD :
    PY=/Applications/FreeCAD.app/Contents/Resources/bin/python
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py build      # modèle, DXF, contrôle des collisions
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py audit      # contrôles + acoustique
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py render     # vues PNG (ouvre FreeCAD)
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py compare    # silhouettes base / variante
Options : --out DOSSIER (par défaut ce dossier), --step (ajoute l'export STEP, environ 160 Mo).

Dans FreeCAD : ouvrir radio_reveil_compact.FCStd. Les valeurs sont dans la feuille Params, comme
dans la base.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
MECA = os.path.dirname(HERE)
FREECAD_LIB = '/Applications/FreeCAD.app/Contents/Resources/lib'      # comme tools/cad.py
if FREECAD_LIB not in sys.path:
    sys.path.append(FREECAD_LIB)
DOC_NAME = "RadioReveilCompact"
FCSTD, STEP, DXF = "radio_reveil_compact.FCStd", "radio_reveil_compact.step", "dibond_compact.dxf"

# Seules différences de valeurs avec la base : alias de Params -> (valeur, commentaire).
OVERRIDES = {
    "h_min": ("129", "variante basse (159 dans la base) : c'est le minimum de la façade, cadre du HP sous le bois du dessus, "
                     "HP aligné sur l'écran"),
    # Façade.
    "pb_x": ("=btn_x", "variante : l'ouverture de la façade est sur l'axe du bouton B1 de la carte (bouton de panneau supprimé)"),
    "pb_z": ("=btn_z", "variante : hauteur du bouton B1 de la carte"),
    "pb_hole": ("11.5", "variante : ouverture de la façade devant le bouton B1, Ø donné par l'utilisateur le 06/12/2026"),
    # Dos, côté audio (gauche) : mêmes places que la base, resserrées en hauteur.
    "amp_z": ("=t_b + 1", "variante basse : ampli à 1 mm de la planche du bas (10 mm dans la base), borniers en haut"),
    "dongle_z": ("=haut - t_w - 1 - dongle_d", "variante basse : PCB DAB à 1 mm sous le bois du dessus, 35 mm au-dessus de l'ampli"),
    "port_x": ("=spk_x + 26", "variante basse : même place que dans la base, cotée depuis l'axe du HP (l'IRM n'est plus à côté)"),
    # Dos, côté secteur et numérique (droite) : l'ESP32 enjambe l'IRM-30 et le convertisseur.
    "irm_x": ("=larg - t_w - 35.5 - irm30_l", "variante basse : IRM horizontal, 12 V à gauche, bornier AC à droite, hors de l'ESP32"),
    "esp_x": ("=irm_x - 5", "variante basse : bord gauche du PCB (micro-USB) ; les jacks s'arrêtent avant le bornier AC de l'IRM"),
    "esp_standoff": ("35", "variante basse : entretoises de 35 mm, le PCB passe 6,5 mm au-dessus de l'IRM (28,5 mm)"),
    "irm_z": ("=esp_z + 8", "variante basse : IRM entre les deux rangées d'entretoises de l'ESP32"),
    "dcdc_x": ("=esp_x + 9", "variante basse : convertisseur couché, bout gauche des pattes ; fils 12 V à gauche, vers le bornier 12 V"),
    "dcdc_z": ("=t_b + 2", "variante basse : bas du convertisseur couché, sous l'IRM"),
    "c8_z": ("24", "variante basse : embase descendue de 10 mm (34 dans la base), avec le porte-fusible"),
    "fuse_z": ("44", "variante basse : porte-fusible descendu de 10 mm (54 dans la base), à droite de l'IRM"),
}

# Paramètres ajoutés par la variante, après pb_nut_h : capuchon rouge posé sur le bouton B1 de la carte.
EXTRA = [
    ("cap_d", "11", "capuchon rouge : Ø supposé, 0,25 mm de jeu dans l'ouverture de 11,5 [À DÉFINIR avec la pièce]"),
    ("cap_proud", "1.5", "capuchon rouge : saillie supposée devant la façade [À DÉFINIR avec la pièce]"),
]
B1_HEIGHT = 10.06      # dessus du bouton B1 au-dessus du PCB principal, dans le STEP de la carte
# Titres de sections de la feuille Params réécrits : début du titre de la base -> titre de la variante.
HEADERS = {
    "# Bouton bleu B1": "# Bouton B1 de la carte : la façade est percée devant lui (variante)",
    "# Bouton marche/arrêt de façade": "# Bouton marche/arrêt : ouverture devant B1 (pb_x, pb_z, pb_hole) et capuchon rouge (cap_d, cap_proud) ; "
                                       "les autres valeurs pb_ décrivent le bouton de panneau de la base et ne servent plus",
}

# Règles de la base qui décrivent l'ancienne implantation : elles sont remplacées par variant_checks().
REPLACED = (
    'Bouton : centré au-dessus de l’écran',
    'Bouton : façade pleine devant le bouton bleu B1',
    'Bouton : tête contre la face avant, écrou contre la face arrière',
    'Bouton : la tête et l’écrou recouvrent le perçage',
    'Bouton : écrou accessible',
    'Bouton : au moins 20 mm libres derrière les broches',
    'Dos : aucune emprise de module n’en recouvre une autre',
    'IRM : grand axe horizontal, entièrement dans la moitié basse',
    'Convertisseur 5 V : debout au-dessus du 12 V',
    'ESP32 : convertisseur à gauche de la carte',
    'Convertisseur : entraxe des perçages du dos dans la plage des encoches',
    'Convertisseur : encoche ouverte au bout de la patte',
)


def base_module():
    """Macro de base, avec les valeurs et l'implantation de la variante. Rien n'est écrit sur le disque."""
    for path in (MECA, os.path.join(MECA, "tools")):
        if path not in sys.path:
            sys.path.insert(0, path)
    import radio_reveil_tuner as base
    known = {alias for alias, value, _ in base.PARAMS if value is not None}
    if set(OVERRIDES) - known:
        raise KeyError("Paramètres absents de la macro de base : %s" % ", ".join(sorted(set(OVERRIDES) - known)))
    params = []
    for a, v, c in base.PARAMS:
        if v is None:
            a = next((new for old, new in HEADERS.items() if a.startswith(old)), a)
        params.append((a,) + OVERRIDES[a] if a in OVERRIDES else (a, v, c))
        if a == "pb_nut_h":
            params += EXTRA
    base.PARAMS = params
    base.DOC_NAME = DOC_NAME
    base.build_push_button = lambda doc, part, p: build_cap(base, doc, part, p)
    # Convertisseur couché : sa longueur suit X. dcdc_x et dcdc_z sont le coin bas gauche des pattes.
    base.DCDC_HOLES = [("Params.dcdc_x + Params.dcdc_l / 2 %s Params.dcdc_pitch / 2" % s, "Params.dcdc_z + Params.dcdc_w / 2") for s in "-+"]
    original = base.container

    def container(doc, parent, name, place, exprs):
        if name == "DCDC_12_5V":
            place, exprs = base.at(0, 0, 0), {"Base.x": "Params.dcdc_x", "Base.y": "Params.dcdc_z"}
        return original(doc, parent, name, place, exprs)
    base.container = container
    # Une formule de la variante cite un alias défini plus bas dans la feuille (irm_z -> esp_z) :
    # FreeCAD ne le résout qu'au recalcul suivant.
    make_params = base.make_params

    def make_params_twice(doc):
        ss = make_params(doc)
        doc.recompute()
        return ss
    base.make_params = make_params_twice
    return base


def build_cap(base, doc, part, p):
    """Capuchon rouge du bouton B1 de la carte, à la place du bouton de panneau de la base.
    Repère façade : z = 0 sur la face avant, z > 0 vers l'avant. Le capuchon est posé sur B1,
    traverse l'ouverture et dépasse de cap_proud. Diamètre et saillie supposés : pièce à définir."""
    import Part
    from FreeCAD import Vector as V
    z0 = -(p["glass_to_pcb"] - B1_HEIGHT) + 0.05
    cap = Part.makeCylinder(p["cap_d"] / 2, p["cap_proud"] - z0, V(0, 0, z0))
    try:
        cap = cap.makeFillet(0.6, [e for e in cap.Edges if e.BoundBox.ZMin > p["cap_proud"] - 0.01])
    except Exception:
        pass
    base.feat(doc, part, "Capuchon_B1", cap, (0.80, 0.05, 0.05))
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'Capuchon rouge du bouton B1 de la carte : ouverture Ø11,5 donnée par l’utilisateur le 06/12/2026 ; '
        'Ø, hauteur et saillie du capuchon supposés, à définir avec la pièce')


def construct(base):
    """Même enchaînement que build() de la macro de base, avec le rapport de la variante : celui de la
    base suppose son implantation (convertisseur debout, bouton au-dessus de l'écran)."""
    import FreeCAD as App
    if base.DOC_NAME in App.listDocuments():
        App.closeDocument(base.DOC_NAME)
    doc = App.newDocument(base.DOC_NAME)
    ss = base.make_params(doc)
    p = {alias: float(ss.get(alias)) for alias, value, _ in base.PARAMS if value is not None}
    wood = base.build_wood(doc, p)
    facade, _ = base.build_facade(doc, p)
    dos, _ = base.build_dos(doc, p)
    base.build_components(doc, p)
    doc.recompute()
    bodies = wood + [facade, dos]
    comps = base.walk_solids(doc.getObject("Composants"))
    report = report_lines(base, p) + base.debit(p)
    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += base.check(bodies, comps) or ["Aucune collision détectée"]
    low = [n for n, (sh, _, k) in comps.items() if k in ("Visserie", "Visserie_facade") and sh.BoundBox.ZMin < -0.01]
    report += ["VIS QUI DÉPASSENT DESSOUS : " + ", ".join(low)] if low else ["Aucune vis ne dépasse sous le boîtier"]
    return doc, p, bodies, comps, report


def report_lines(base, p):
    """Rapport de construction de la variante."""
    xy = lambda pts: " ; ".join("%.1f / %.2f" % (x, z) for x, z in pts)
    jeux = base.port_clearances(p)
    ps = base.panel_screws(p)
    return [
        "Boîtier : L %.1f x P %.0f x H %.0f mm (bois %.0f, panneaux %g) ; volume ≈ %.1f L ; avec les pieds, hauteur %.0f mm"
        % (p["larg"], p["prof"], p["haut"], p["t_w"], p["t_d"], p["larg"] * p["prof"] * p["haut"] / 1e6, p["haut"] + p["foot_h"]),
        "Écran : centre X %.1f, Z %.1f ; HP : X %.1f, Z %.1f ; bois visible %.0f mm (côtés et dessus), façade jusqu'en bas ; "
        "façade visible au-dessus du verre %.1f mm, au-dessus de la grille %.1f mm"
        % (p["win_xc"], p["win_z"], p["spk_x"], p["spk_z"], p["t_w"] - p["rb"], p["haut"] - p["t_w"] + p["rb"] - p["win_z1"],
           p["haut"] - p["t_w"] + p["rb"] - p["spk_z"] - p["grille_cut"] / 2),
        "Bouton marche/arrêt : bouton B1 de la carte, à travers une ouverture Ø%.1f de la façade en X %.1f, Z %.1f ; capuchon rouge Ø%.1f "
        "en saillie de %.1f mm (Ø et saillie supposés) ; plus de bouton de panneau"
        % (p["pb_hole"], p["pb_x"], p["pb_z"], p["cap_d"], p["cap_proud"]),
        "Dos : ESP32 sur entretoises de %.0f mm, PCB X %.1f à %.1f, Z %.1f à %.1f, par-dessus l'IRM-30 (X %.1f à %.1f, Z %.1f à %.1f, "
        "%.1f mm sous le PCB) et le convertisseur couché (X %.1f à %.1f, Z %.1f à %.1f) ; bornier AC de l'IRM, embase C8 (Z %.1f) et "
        "porte-fusible (Z %.1f) à droite de l'ESP32 ; ampli Z %.1f à %.1f, PCB DAB Z %.1f à %.1f, soit %.1f mm entre eux"
        % (p["esp_standoff"], p["esp_x"], p["esp_x"] + p["esp_d"], p["esp_z"], p["esp_z"] + p["esp_w"],
           p["irm_x"], p["irm_x"] + p["irm30_l"], p["irm_z"], p["irm_z"] + p["irm30_w"], p["esp_standoff"] - p["irm30_h"],
           p["dcdc_x"], p["dcdc_x"] + p["dcdc_l"], p["dcdc_z"], p["dcdc_z"] + p["dcdc_w"], p["c8_z"], p["fuse_z"],
           p["amp_z"], p["amp_z"] + p["amp_d"], p["dongle_z"], p["dongle_z"] + p["dongle_d"], p["dongle_z"] - p["amp_z"] - p["amp_d"]),
        "Perçages du dos (X / Z) : ESP32 Ø3,4 en %s ; IRM-30 Ø3,4 en %s ; convertisseur Ø3,4 en %s ; ampli Ø3,4 en %s ; "
        "C8 Ø%.1f en %.1f et %.1f / %.1f ; porte-fusible Ø%.1f à deux plats de %.1f en %.1f / %.1f ; SMA Ø%.1f en %.1f / %.1f"
        % (xy(base.esp_holes(p)), xy(base.irm_holes(p)), xy(base.dcdc_holes(p)), xy(base.amp_holes(p)),
           p["c8_fix_d"], p["c8_x"] - p["c8_pitch"] / 2, p["c8_x"] + p["c8_pitch"] / 2, p["c8_z"],
           p["fuse_d"] + p["fuse_clear"], p["fuse_flat"] + p["fuse_clear"], p["fuse_x"], p["fuse_z"], p["sma_hole"], p["sma_x"], p["sma_z"]),
        "Volume intérieur géométrique avant composants : %.3f L (charge bass-reflex, l'air ne passe que par l'évent)"
        % ((p["larg"] - 2 * p["t_w"]) * (p["haut"] - p["t_w"] - p["t_b"]) * (p["Dw"] - 2 * (p["rec"] + p["t_d"])) / 1e6),
        "Évent Xuniu 35 x 80 : perçage Ø%.0f du dos en X %.1f, Z %.1f ; tube Ø%.0f, bout à %.1f mm de la façade ; jeux : aimant du HP %.1f mm "
        "(sur %.1f mm de long), planche du bas %.1f mm, ampli %.1f mm"
        % (p["port_hole"], p["port_x"], p["port_z"], p["port_tail_d"], jeux["facade"], jeux["aimant"], jeux["recouvrement_aimant"],
           jeux["planche_bas"], jeux["ampli"]),
        "Panneaux : %d vis à bois Ø3 x %.0f chacun (%g mm dans le chêne), en X %s et Z %s ; joints du bois en Z %.1f (dessus / côtés) "
        "et en X %.1f et %.1f (côtés / planche du bas)"
        % (len(ps), p["panel_screw"], p["panel_screw"] - p["t_d"], " / ".join("%.2f" % x for x in sorted({x for x, _ in ps})),
           " / ".join("%.1f" % z for z in sorted({z for _, z in ps})), p["haut"] - p["t_w"], p["t_w"], p["larg"] - p["t_w"]),
        "Pieds Ø%.0f x %.0f sous la planche du bas, axes en X %s et Y %s"
        % (p["foot_d"], p["foot_h"], " / ".join("%.1f" % x for x in sorted({x for x, _ in base.foot_positions(p)})),
           " / ".join("%.1f" % y for y in sorted({y for _, y in base.foot_positions(p)}))),
    ]


def build(out, step=False):
    import FreeCAD as App
    base = base_module()
    doc, p, bodies, comps, report = construct(base)
    for line in report:
        print(line, flush=True)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'controle_mecanique.json'), 'w') as f:
        json.dump({'variante': 'basse', 'dimensions_mm': {k: p[k] for k in ('larg', 'prof', 'haut')},
                   'params_modifies': {a: v for a, (v, _) in OVERRIDES.items()}, 'params': p, 'report': report,
                   'discovery_source_sha256': doc.getObject('Disco').SourceSHA256,
                   'limites': ['CAO partielle des cartes, références à confirmer',
                               'Vérification géométrique uniquement ; isolation secteur, échauffement et CEM non certifiés']},
                  f, indent=2, ensure_ascii=False)
    if step:      # export de la base dans un dossier temporaire : seul le STEP en est gardé
        tmp = tempfile.mkdtemp(prefix='compact_step_')
        previous = os.environ.get('RADIO_OUT')
        os.environ['RADIO_OUT'] = tmp
        try:
            base.export(doc, p, bodies)
        finally:
            if previous is None:
                del os.environ['RADIO_OUT']
            else:
                os.environ['RADIO_OUT'] = previous
        shutil.move(os.path.join(tmp, 'radio_reveil_tuner.step'), os.path.join(out, STEP))
        shutil.rmtree(tmp, ignore_errors=True)
    if App.GuiUp:
        base.radio_lib.style_document(doc)
    doc.saveAs(os.path.join(out, FCSTD))
    B = {b.Name: b for b in bodies}
    panels = [("facade", B["Facade"], doc.getObject("Plan_facade")), ("dos", B["Dos"], doc.getObject("Plan_dos"))]
    base.write_dxf(os.path.join(out, DXF), [base.face_outline(b, pl) for _, b, pl in panels], p["larg"] + 40, [n for n, _, _ in panels])
    return 1 if [line for line in report if line.startswith(('COLLISION', 'ERREUR', 'VIS QUI'))] else 0


def variant_checks(doc, base, p):
    """Contrôles propres à la variante, à la place des règles REPLACED de la base.
    Renvoie (contrôles passés, erreurs, mesures)."""
    import FreeCAD as App
    import Part
    V = App.Vector
    comps = base.walk_solids(doc.Composants)
    bodies = [doc.getObject(n) for n in ('Dessus', 'Dessous', 'Cote_G', 'Cote_D', 'Facade', 'Dos')]
    passed, errors = [], []

    def require(condition, description):
        (passed if condition else errors).append(description)

    def near(a, b):
        return abs(a - b) < .01

    def S(name):
        return comps[name][0]

    def group(*keys):
        return [(n, s) for n, (s, _, k) in comps.items() if k in keys]

    def dist(xs, ys):
        return min(a.distToShape(b)[0] for a in xs for b in ys)

    def blocked(box, skip):
        """Volume de matière dans une boîte de dégagement, hors l'ensemble « skip »."""
        solids = [s for n, (s, _, k) in comps.items() if k != skip and s.BoundBox.intersect(box.BoundBox)] + [b.Shape for b in bodies]
        return sum(box.common(s).Volume for s in solids)

    # Ouverture de la façade devant le bouton B1 de la carte, capuchon rouge.
    cap, facade = S('Capuchon_B1'), doc.Facade.Shape
    boards = [s for _, s in group('Disco')]

    def hole(r):
        return Part.makeCylinder(r, p['t_d'] + 2, V(p['btn_x'], p['rec'] - 1, p['btn_z']), V(0, 1, 0)).common(facade).Volume < .001
    require(near(p['pb_hole'], 11.5) and near(p['pb_x'], p['btn_x']) and near(p['pb_z'], p['btn_z']) and hole(p['pb_hole'] / 2 - .02)
            and not hole(p['pb_hole'] / 2 + .3), 'Bouton : ouverture Ø11,5 de la façade sur l’axe du bouton B1 de la carte')
    require(not [n for n in ('Bouton_corps', 'Bouton_ecrou', 'Bouton_poussoir', 'Bouton_broches') if n in comps or doc.getObject(n)],
            'Bouton : bouton de panneau supprimé')
    b1 = Part.makeCylinder(p['btn_cap'] / 2, p['glass_to_pcb'], V(p['btn_x'], p['rec'] + p['t_d'], p['btn_z']), V(0, 1, 0))
    b1_seen = [c for c in (s.common(b1) for s in boards) if c.Volume > .01]
    require(bool(b1_seen) and (p['pb_hole'] - p['btn_cap']) / 2 >= .5,
            'Bouton : bouton B1 de la carte (Ø%g) au droit de l’ouverture, 0,5 mm au moins autour de lui' % p['btn_cap'])
    cap_gap = dist([cap], boards)
    require(cap.common(facade).Volume < .001 and all(cap.common(s).Volume < .001 for s in boards) and cap_gap <= .2
            and (p['pb_hole'] - p['cap_d']) / 2 >= .2,
            'Bouton : capuchon posé sur B1, dans l’ouverture sans toucher la façade (0,2 mm de jeu radial au moins)')
    color = doc.getObject('Capuchon_B1').Couleur
    require(near(facade.BoundBox.YMin - cap.BoundBox.YMin, p['cap_proud']) and p['cap_proud'] >= 1 and color[0] > .6 and max(color[1:3]) < .2,
            'Bouton : capuchon rouge, en saillie de %g mm devant la façade' % p['cap_proud'])
    opening = Part.makeCylinder(p['pb_hole'] / 2, p['t_d'], V(p['btn_x'], p['rec'], p['btn_z']), V(0, 1, 0))
    screw_gap = dist([opening], [s for n, s in group('Visserie_facade') if n.startswith('Vis_')])
    edge_gap = min(p['win_z0'] - p['btn_z'], p['btn_z'] - facade.BoundBox.ZMin) - p['pb_hole'] / 2
    require(screw_gap >= 10 and edge_gap >= 10, 'Bouton : ouverture à 10 mm au moins des vis de la façade, de la fenêtre de l’écran et du bas du panneau')

    # Empilement au dos : seul l'ESP32 enjambe d'autres modules.
    inner = Part.makeBox(p['larg'] - 2 * p['t_w'], p['Dw'] - 2 * (p['rec'] + p['t_d']), p['haut'] - p['t_w'] - p['t_b'],
                         V(p['t_w'], p['rec'] + p['t_d'], p['t_b']))
    merge = {'Entretoises_ampli': 'Ampli_TPA3118', 'Cable_SMB': 'SMA_antenne'}
    on_back = ('IRM_30_12ST', 'DCDC_12_5V', 'ESP32_Audio_Kit', 'Ampli_TPA3118', 'DAB_PCB_nu', 'Porte_fusible', 'Embase_C8',
               'Event_bass_reflex', 'SMA_antenne')
    footprints = {}
    for n, (s, _, k) in comps.items():
        k = merge.get(k, k)
        if k not in on_back or s.BoundBox.YMin >= p['y_din'] - .01:      # ce qui est entièrement derrière le dos ne compte pas
            continue
        bb = (s if s.BoundBox.YMax <= p['y_din'] + .01 else s.common(inner)).BoundBox
        x0, x1, z0, z1 = footprints.get(k, (1e9, -1e9, 1e9, -1e9))
        footprints[k] = (min(x0, bb.XMin), max(x1, bb.XMax), min(z0, bb.ZMin), max(z1, bb.ZMax))

    def spacing(a, b):
        """Écart entre deux emprises rectangulaires sur le dos ; négatif si elles se recouvrent."""
        dx, dz = max(a[0] - b[1], b[0] - a[1]), max(a[2] - b[3], b[2] - a[3])
        return max(dx, dz) if min(dx, dz) < 0 else math.hypot(dx, dz)
    spacings = {'%s / %s' % (a, b): spacing(footprints[a], footprints[b]) for a in sorted(footprints) for b in sorted(footprints) if a < b}
    stacked = sorted(k for k, v in spacings.items() if v <= 0)
    apart = sorted(((k, v) for k, v in spacings.items() if v > 0), key=lambda kv: kv[1])
    require(set(footprints) == set(on_back) and stacked == ['DCDC_12_5V / ESP32_Audio_Kit', 'ESP32_Audio_Kit / IRM_30_12ST'],
            'Dos : seul l’ESP32 enjambe d’autres modules (IRM-30 et convertisseur) ; aucune autre emprise ne se recouvre')
    esp_all = [s for _, s in group('ESP32_Audio_Kit')]
    standoffs = [S('ESP_entretoise%d' % i) for i in range(4)]
    esp_board = [s for n, s in group('ESP32_Audio_Kit') if not n.startswith('ESP_entretoise')]
    under = [s for _, s in group('IRM_30_12ST', 'DCDC_12_5V')]
    board_gap, standoff_gap = dist(esp_board, under), dist(standoffs, under)
    require(board_gap >= p['esp_below'] + 2, 'ESP32 : PCB à %g mm au moins au-dessus de l’IRM-30 et du convertisseur (soudures de %g mm dégagées)'
            % (p['esp_below'] + 2, p['esp_below']))
    require(standoff_gap >= 1.5, 'ESP32 : entretoises à 1,5 mm au moins de l’IRM-30 et du convertisseur')
    eb, irm = S('ESP_PCB').BoundBox, S('IRM30_semelle').BoundBox
    so_low = max(s.BoundBox.ZMax for s in standoffs if s.BoundBox.Center.z < eb.Center.z)
    so_high = min(s.BoundBox.ZMin for s in standoffs if s.BoundBox.Center.z > eb.Center.z)
    require(near(irm.XLength, 91) and near(irm.ZLength, 39.5) and so_low < irm.ZMin and irm.ZMax < so_high,
            'IRM : grand axe horizontal, sous l’ESP32, entre ses deux rangées d’entretoises')
    esp_xmax = max(s.BoundBox.XMax for s in esp_all)
    ac = S('IRM30_bornier_AC').BoundBox
    require(ac.XMin >= esp_xmax + 1 and S('IRM30_bornier_DC').BoundBox.Center.x < irm.Center.x,
            'IRM : bornier secteur à droite, non recouvert par l’ESP32 ; bornier 12 V à gauche')
    mains = [s for n, s in group('IRM_30_12ST', 'Porte_fusible', 'Embase_C8') if n.startswith(('IRM30_bornier_AC', 'Fusible_', 'C8_corps'))]
    mains_gap = dist(esp_all, mains)
    require(mains_gap >= 8, 'Secteur : bornier AC, porte-fusible et embase C8 à 8 mm au moins de l’ESP32 et de ses entretoises')

    # Convertisseur couché sous l'IRM.
    dc, ears = S('DCDC_corps').BoundBox, S('DCDC_pattes')
    require(dc.XLength > dc.ZLength and irm.ZMin - dc.ZMax >= 1.5 and S('DCDC_fil0').BoundBox.Center.x < dc.Center.x,
            'Convertisseur 5 V : couché sous l’IRM-30, à 1,5 mm au moins, fils 12 V du côté du bornier 12 V')
    dh = base.dcdc_holes(p)
    e_dc = abs(dh[1][0] - dh[0][0])
    require(len(dh) == 2 and near(dh[0][1], dh[1][1]) and p['dcdc_pitch_min'] + 1 <= e_dc <= p['dcdc_pitch_max'] - 1,
            'Convertisseur : entraxe des perçages du dos dans la plage des encoches, au moins 1 mm de rattrapage de chaque côté')
    xd, zd, wn = p['dcdc_x'] + p['dcdc_l'] / 2, p['dcdc_z'] + p['dcdc_w'] / 2, p['dcdc_notch'] - .1
    for s in (-1, 1):
        x0, x1 = xd + s * p['dcdc_pitch_min'] / 2, xd + s * (p['dcdc_l'] / 2 + 1)
        channel = Part.makeBox(abs(x1 - x0), 10, wn, V(min(x0, x1), p['y_din'] - 8, zd - wn / 2))
        require(channel.common(ears).Volume < .001, 'Convertisseur : encoche ouverte au bout de la patte, côté %s' % ('gauche' if s < 0 else 'droit'))

    # Accès aux prises de l'ESP32, carte en place.
    left = [S(n).BoundBox for n in ('ESP_USB_UART', 'ESP_USB_POWER', 'ESP_microSD')]
    y0, y1 = min(b.YMin for b in left) - 4, max(b.YMax for b in left) + 4
    z0, z1 = min(b.ZMin for b in left) - 2, max(b.ZMax for b in left) + 2
    usb_blocked = blocked(Part.makeBox(40, y1 - y0, z1 - z0, V(min(b.XMin for b in left) - 40.1, y0, z0)), 'ESP32_Audio_Kit')
    require(usb_blocked < 1, 'ESP32 : 40 mm libres à gauche des micro-USB et de la microSD, carte en place')
    jacks = [S(n).BoundBox for n in ('ESP_jack_casque', 'ESP_jack_ligne')]
    y0, y1 = min(b.YMin for b in jacks) - 2, max(b.YMax for b in jacks) + 2
    z0, z1 = min(b.ZMin for b in jacks) - 2, max(b.ZMax for b in jacks) + 2
    jack_blocked = blocked(Part.makeBox(35, y1 - y0, z1 - z0, V(esp_xmax + .1, y0, z0)), 'ESP32_Audio_Kit')
    require(jack_blocked < 1, 'ESP32 : 35 mm libres à droite des jacks, de quoi brancher une fiche droite')

    # Face extérieure du dos : les vis ne rencontrent ni collerette, ni bride, ni capuchon, ni antenne.
    outside = [s for n, (s, _, _) in comps.items()
               if n in ('Event_tube', 'C8_bride', 'Fusible_capuchon', 'SMA_ecrou_ext', 'Ant_ecrou_SMA', 'Ant_rotule', 'Ant_brin')]
    screws = [s for n, s in group('Visserie') if n.startswith('Vis_') and not n.startswith('Vis_C8')]
    outside_gap = dist(screws, outside)
    require(len(outside) == 7 and outside_gap >= .5, 'Dos, face extérieure : vis à 0,5 mm au moins de la collerette de l’évent, de la bride C8, '
            'du capuchon du fusible et de l’antenne')
    measures = {'bouton': {'ouverture_mm': {'x': round(p['pb_x'], 3), 'z': round(p['pb_z'], 3), 'diametre': p['pb_hole']},
                           'jeu_radial_capuchon_mm': (p['pb_hole'] - p['cap_d']) / 2, 'capuchon_au_dessus_de_B1_mm': round(cap_gap, 2),
                           'ouverture_aux_vis_de_facade_mm': round(screw_gap, 2), 'ouverture_a_la_fenetre_et_au_bas_mm': round(edge_gap, 2)},
                'emprises_qui_se_recouvrent_au_dos': stacked,
                'ecarts_mini_entre_les_autres_emprises_du_dos_mm': {k: round(v, 2) for k, v in apart[:6]},
                'esp32_pcb_au_dessus_des_modules_enjambes_mm': round(board_gap, 2), 'esp32_entretoises_aux_modules_enjambes_mm': round(standoff_gap, 2),
                'secteur_a_esp32_mm': round(mains_gap, 2), 'convertisseur_sous_irm_mm': round(irm.ZMin - dc.ZMax, 2),
                'entraxe_convertisseur_mm': e_dc, 'vis_du_dos_aux_pieces_exterieures_mm': round(outside_gap, 2)}
    return passed, errors, measures


def bass(acoustics, volume_l, length_mm, bore_mm):
    """Réponse idéale du bass-reflex (modèle de tools/acoustics.py) pour un volume net et un tube."""
    driver = next(iter(acoustics.DRIVERS.values()))
    fb = acoustics.port_tuning(volume_l, bore_mm, length_mm)
    level = lambda f: 20 * math.log10(abs(acoustics.vented_response(f, driver, volume_l, fb)))
    freqs = [20 * (1000 / 20) ** (i / 4000) for i in range(4001)]
    peak = max(freqs, key=level)
    f3 = max((f for f in freqs if f < peak and level(f) < -3), default=None)
    return {'volume_net_l': volume_l, 'longueur_tube_mm': length_mm, 'diametre_interieur_mm': bore_mm, 'accord_hz': round(fb, 1),
            'pic_db': round(level(peak), 2), 'pic_hz': round(peak), 'gain_60_hz_db': round(level(60), 1),
            'gain_80_hz_db': round(level(80), 1), 'gain_100_hz_db': round(level(100), 1),
            'coupure_basse_a_moins_3_db_hz': None if f3 is None else round(f3, 1)}


def audit(out):
    import FreeCAD as App
    base = base_module()
    from validate import validate
    import acoustics
    doc = App.openDocument(os.path.join(out, FCSTD))
    # Le contrôle de la base mesure le bouton de panneau par ses pièces (Bouton_corps…) et s'arrête s'il
    # n'en trouve aucune. Le temps de ce contrôle, le capuchon lui est présenté sous ce nom ; les
    # règles du bouton de panneau sont de toute façon remplacées (REPLACED).
    walk = base.walk_solids
    base.walk_solids = lambda g: {('Bouton_corps' if n == 'Capuchon_B1' else n): v for n, v in walk(g).items()}
    try:
        result = validate(doc, base)
    finally:
        base.walk_solids = walk
    p = {alias: float(doc.Params.get(alias)) for alias, value, _ in base.PARAMS if value is not None}
    dropped = sorted(t for t in result['checks'] + result['errors'] if t.startswith(REPLACED))
    kept = [t for t in result['checks'] if not t.startswith(REPLACED)]
    passed, errors, measures = variant_checks(doc, base, p)
    result['checks'] = kept + passed
    result['errors'] = [t for t in result['errors'] if not t.startswith(REPLACED)] + errors
    result['checks_passed'] = len(result['checks'])
    # Ces mesures de la base supposent son implantation (convertisseur debout à gauche de l'ESP32, ESP32 au-dessus de l'IRM).
    for k in ('ecart_ESP_IRM_en_hauteur_mm', 'ecart_convertisseur_ESP32_mm', 'prises_USB_ESP32_au_dessus_du_convertisseur_mm',
              'ecarts_mini_entre_emprises_du_dos_mm', 'ecart_12V_5V_vertical_mm', 'ecart_DCDC_antenne_vertical_mm', 'entraxe_convertisseur_mm'):
        result['mesures'].pop(k, None)
    for k in ('tete_au_verre_mm', 'profondeur_derriere_la_facade_mm', 'libre_derriere_les_broches_mm'):      # bouton de panneau de la base
        result['mesures'].get('bouton_facade', {}).pop(k, None)
    # L'avertissement de la base sur B1 suppose une façade pleine devant lui.
    result['avertissements'] = [w for w in result['avertissements'] if not w.startswith('Bouton bleu B1')]
    result['avertissements'].insert(0, 'Capuchon rouge du bouton B1 : Ø %g et saillie %g mm supposés, pièce à définir. Avec %.2f mm de jeu radial '
                                    'dans l’ouverture de Ø%g, le centrage de la carte derrière la façade compte.'
                                    % (p['cap_d'], p['cap_proud'], (p['pb_hole'] - p['cap_d']) / 2, p['pb_hole']))
    result['mesures']['variante'] = measures
    result['variante'] = {'nom': 'basse', 'params_modifies': {a: v for a, (v, _) in OVERRIDES.items()},
                          'controles_de_la_base_conserves': len(kept), 'controles_propres_a_la_variante': len(passed) + len(errors),
                          'regles_de_la_base_remplacees': dropped}
    with open(os.path.join(out, 'validation.json'), 'w') as f:
        json.dump(result, f, indent=2, ensure_ascii=False)
    ev = result['mesures']['event']
    study = {'date': '2026-12-06', 'modele': 'tools/acoustics.py : bass-reflex idéal, sans pertes ; à confirmer par la mesure',
             'variante_basse': bass(acoustics, ev['volume_net_estime_l'], ev['longueur_tube_mm'], ev['diametre_interieur_suppose_mm'])}
    ref = os.path.join(MECA, 'validation.json')
    if os.path.exists(ref):
        with open(ref) as f:
            eb = json.load(f).get('mesures', {}).get('event')
        if eb:
            study['base'] = bass(acoustics, eb['volume_net_estime_l'], eb['longueur_tube_mm'], eb['diametre_interieur_suppose_mm'])
    with open(os.path.join(out, 'etude_acoustique.json'), 'w') as f:
        json.dump(study, f, indent=2, ensure_ascii=False)
    m = result['mesures']
    print('Boîtier : L %.1f x P %.0f x H %.0f mm ; volume intérieur brut %.3f L' % (m['largeur_mm'], m['profondeur_mm'], m['hauteur_mm'], m['volume_interieur_brut_l']), flush=True)
    print('Contrôles passés : %d (dont %d de la base, inchangés, et %d propres à la variante) ; erreurs : %d'
          % (result['checks_passed'], len(kept), len(passed), len(result['errors'])), flush=True)
    for e in result['errors']:
        print('ERREUR', e, flush=True)
    for w in result['avertissements']:
        print('AVERTISSEMENT', w, flush=True)
    print('Règles de la base remplacées :', ' | '.join(dropped), flush=True)
    print('Mesures de la variante', json.dumps(measures, ensure_ascii=False), flush=True)
    for k, v in study.items():
        if isinstance(v, dict):
            print('Acoustique', k, json.dumps(v, ensure_ascii=False), flush=True)
    return 1 if result['errors'] else 0


def render(out):
    """Vues PNG par l'outil de la base (tools/cad.py render), sur une copie du document."""
    tmp = tempfile.mkdtemp(prefix='compact_rendu_')
    shutil.copy2(os.path.join(out, FCSTD), os.path.join(tmp, 'radio_reveil_tuner.FCStd'))
    code = subprocess.run([sys.executable, os.path.join(MECA, 'tools', 'cad.py'), 'render', '--out', tmp],
                          env=dict(os.environ, LANG='fr_FR.UTF-8')).returncode
    done = [n for n in sorted(os.listdir(tmp)) if n.startswith('tuner_') and n.endswith('.png')]
    for name in done:
        shutil.move(os.path.join(tmp, name), os.path.join(out, 'compact_' + name[len('tuner_'):]))
    if done:      # le document stylé par le rendu remplace celui de la construction, comme dans la base
        shutil.move(os.path.join(tmp, 'radio_reveil_tuner.FCStd'), os.path.join(out, FCSTD))
    shutil.rmtree(tmp, ignore_errors=True)
    print('Vues :', ', '.join('compact_' + n[len('tuner_'):] for n in done) or 'aucune', flush=True)
    return code if not done else 0


def compare(out):
    """Silhouettes de la base (pointillé) et de la variante (trait plein), à la même échelle."""
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.patches import Circle, FancyBboxPatch, Rectangle
    with open(os.path.join(out, 'controle_mecanique.json')) as f:
        p = json.load(f)['params']
    with open(os.path.join(MECA, 'validation.json')) as f:
        mb = json.load(f)['mesures']
    Wb, Db, Hb = mb['largeur_mm'], mb['profondeur_mm'], mb['hauteur_mm']
    W, D, H = p['larg'], p['Dw'], p['haut']
    frame = p['t_w'] - p['rb']
    gapx = 45
    fig, ax = plt.subplots(figsize=(13, 6.2))
    grey, black = '0.55', '0.1'

    def fr(v):
        return ('%g' % v).replace('.', ',')

    def box(x, w, h, base_style):
        style = dict(fill=False, ec=grey, lw=1.2, ls=(0, (5, 4))) if base_style else dict(fill=False, ec=black, lw=1.6)
        r = p['r_top']
        ax.add_patch(FancyBboxPatch((x + r, r - 40), w - 2 * r, h - 2 * r + 40, boxstyle='round,pad=%g' % r, clip_on=True, **style))

    # Vue de face.
    box(0, Wb, Hb, True)
    box(0, W, H, False)
    ax.add_patch(Rectangle((frame, 0), W - 2 * frame, H - frame, fill=True, fc='0.93', ec=black, lw=0.8))
    ax.add_patch(FancyBboxPatch((p['win_x0'] + p['win_r'], p['win_z0'] + p['win_r']), p['win_x1'] - p['win_x0'] - 2 * p['win_r'],
                                p['win_z1'] - p['win_z0'] - 2 * p['win_r'], boxstyle='round,pad=%g' % p['win_r'], fc='0.25', ec=black, lw=0.8))
    ax.add_patch(Circle((p['spk_x'], p['spk_z']), p['grille_cut'] / 2, fc='0.6', ec=black, lw=0.8))
    ax.add_patch(Circle((p['pb_x'], p['pb_z']), p['pb_hole'] / 2, fc='#c81e1e', ec=black, lw=0.8))
    pb_base = (p['win_xc'], (p['win_z1'] + Hb - p['t_w'] + p['rb']) / 2)      # bouton de la base : centré au-dessus de l'écran
    ax.add_patch(Circle(pb_base, p['pb_head_d'] / 2, fill=False, ec=grey, lw=1.0, ls=(0, (3, 3))))
    # Vue de côté (profil), façade à gauche.
    x0 = Wb + gapx
    box(x0, Db, Hb, True)
    box(x0, D, H, False)
    for y in (p['rec'], D - p['rec'] - p['t_d']):
        ax.add_patch(Rectangle((x0 + y, 0), p['t_d'], H - frame, fc='0.25', ec='none'))
    ax.plot([-8, x0 + Db + 8], [0, 0], color='0.3', lw=0.8)
    ax.add_patch(Rectangle((-8, -40), x0 + Db + 16, 40, fc='white', ec='none', zorder=3))
    txt = dict(ha='center', va='bottom', fontsize=10)
    ax.text(Wb / 2, Hb + 5, 'Base : %s x %s x %s mm' % (fr(Wb), fr(Db), fr(Hb)), color=grey, **txt)
    ax.text(Wb / 2, -6, 'Variante basse : %s x %s x %s mm (largeur x profondeur x hauteur)' % (fr(W), fr(D), fr(H)),
            color=black, ha='center', va='top', fontsize=11, zorder=4)
    ax.text(Wb / 2, -15, 'Pointillé : base. Trait plein : variante. Même échelle, posées sur le même plan.', color=grey,
            ha='center', va='top', fontsize=9, zorder=4)
    ax.text(x0 + Db / 2, Hb + 5, 'Profondeur inchangée, %s mm' % fr(D) if D == Db else 'Profondeur : %s -> %s mm' % (fr(Db), fr(D)),
            color=black, **txt)
    if Hb != H:
        ax.annotate('', xy=(Wb + 12, Hb), xytext=(Wb + 12, H), arrowprops=dict(arrowstyle='<->', color=black, lw=0.9))
        ax.text(Wb + 15, (Hb + H) / 2, '-%s mm' % fr(Hb - H), ha='left', va='center', fontsize=10)
    ax.text(Wb / 2, Hb + 16, 'Vue de face', ha='center', va='bottom', fontsize=11, weight='bold')
    ax.text(x0 + Db / 2, Hb + 16, 'Vue de côté', ha='center', va='bottom', fontsize=11, weight='bold')
    ax.set_xlim(-12, x0 + Db + 12)
    ax.set_ylim(-24, Hb + 28)
    ax.set_aspect('equal')
    ax.axis('off')
    fig.savefig(os.path.join(out, 'comparaison_base_compact.png'), dpi=130, bbox_inches='tight', facecolor='white')
    print('comparaison_base_compact.png', flush=True)
    return 0


def main(argv):
    args = [a for a in argv if not a.startswith('--')]
    out = HERE
    if '--out' in argv:
        out = os.path.abspath(argv[argv.index('--out') + 1])
        args = [a for a in args if os.path.abspath(a) != out]
    action = args[0] if args else None
    if action == 'build':
        return build(out, step='--step' in argv)
    if action == 'audit':
        return audit(out)
    if action == 'render':
        return render(out)
    if action == 'compare':
        return compare(out)
    try:
        import FreeCAD as App
    except ImportError:
        App = None
    if App is not None and App.GuiUp:      # exécuté comme macro dans FreeCAD : construit le document, sans rien écrire
        base = base_module()
        doc = construct(base)[0]
        base.radio_lib.style_document(doc)
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    code = main(sys.argv[1:])
    if not getattr(sys.modules.get('FreeCAD'), 'GuiUp', False):      # jamais depuis l'interface de FreeCAD
        sys.stdout.flush()
        os._exit(code)      # l'arrêt normal de FreeCAD embarqué peut planter sur macOS, une fois tout écrit
