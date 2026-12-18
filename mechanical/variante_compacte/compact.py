# -*- coding: utf-8 -*-
"""
Version basse du boîtier « Tuner 1975 » : la version des panneaux fabriqués par JLCPCB (07/12/2026).
Les sorties de la version haute (159 mm) ont été supprimées le 07/12/2026.

Ce script importe la macro de base (../radio_reveil_tuner.py), qui reste la bibliothèque de
construction, remplace des valeurs de la feuille Params (OVERRIDES ci-dessous), couche le
convertisseur 5 V et construit son propre document FreeCAD. Les panneaux affichés sont les circuits
JLCPCB eux-mêmes (cartes KiCad de ../facades_pcb exportées par kicad-cli) ; les panneaux PartDesign
restent dans le document, masqués, pour les contrôles et le DXF.

But : gagner en hauteur (159 -> 129 mm). Profondeur (122 mm) et largeur (260,5 mm) inchangées.

Ce qui ne change pas : l'assemblage (U de 18 mm assemblé d'onglet à 45°, planche du bas,
feuillures, panneaux en circuit imprimé vissés), la visserie, les pièces achetées, et le panneau
qui porte chaque élément.

14/12/2026 : bois en teck de 18 mm. La planche du bas passe à 18 mm en montant de 6 mm (t_bh) : son
dessous reste à fleur du bas des panneaux, le boîtier garde 129 mm de haut. Deux saignées sur toute la
largeur (feuillures avant et arrière) et une dans la profondeur (tube de l'évent), de 6 mm de profondeur,
ramènent le bois à Z t_b sous les pièces qui descendent plus bas que 18 mm. Pas de fiche jack : la sortie
CN11 est soudée directement sur la prise de la carte. Shield, nappe et fils dessinés (cablage.py).

Ce qui change :
  - au dos, l'ESP32 passe sur des entretoises de 35 mm et enjambe l'alimentation IRM-30 et le
    convertisseur 5 V couché (empilement à nouveau admis par l'utilisateur le 06/12/2026) ;
  - en façade, le bouton de panneau est supprimé (demande de l'utilisateur du 06/12/2026) : la
    façade est percée à Ø11,5 devant le bouton B1 de la carte, qui reçoit le bouton d'appui blanc
    imprimé : le STEP envoyé à JLC3DP (../bouton_poussoir), importé tel quel (14/12/2026).
  - boutons B1 et B2 de la carte : retirés du STEP de la carte, qui les place 2,15 mm à côté du perçage
    et 0,61 mm trop loin de la façade, et redessinés aux cotes relevées par l'utilisateur : B1 sur l'axe
    du perçage, dessus de son poussoir 2,5 mm sous la face avant (14/12/2026).

Lancement, depuis la racine du dépôt, avec le Python de FreeCAD :
    PY=/Applications/FreeCAD.app/Contents/Resources/bin/python
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py build      # modèle, DXF, contrôle des collisions
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py audit      # contrôles + acoustique
    LANG=fr_FR.UTF-8 $PY mechanical/variante_compacte/compact.py render     # vues PNG (ouvre FreeCAD)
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
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import cablage  # noqa: E402  (saignées de la planche du bas, nappe et fils : variante du 14/12/2026)
DOC_NAME = "RadioReveilCompact"
FCSTD, STEP, DXF = "radio_reveil_compact.FCStd", "radio_reveil_compact.step", "dibond_compact.dxf"
# Panneaux JLCPCB : panneau du modèle -> carte KiCad de ../facades_pcb, et couleur de chaque couche exportée.
PCB_DIR = os.path.join(MECA, "facades_pcb")
PCB_BOARDS = (("Facade", "tuner1975_front_panel"), ("Dos", "tuner1975_back_panel"))
PCB_LAYERS = {"PCB": ("FR4", (0.72, 0.68, 0.45)), "copper": ("cuivre_ENIG", (0.83, 0.68, 0.21)),
              "soldermask": ("vernis_noir", (0.05, 0.05, 0.06)), "silkscreen": ("serigraphie", (0.95, 0.95, 0.94))}
KICAD_CLI = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"
# Shield de la Discovery (hardware/shield_discovery) : carte KiCad exportée avec ses composants.
SHIELD_PCB = os.path.join(os.path.dirname(MECA), "hardware", "shield_discovery", "shield_discovery.kicad_pcb")
SHIELD_ORIGIN = "120x70mm"      # centre de la broche D15 dans la carte KiCad (X0, Y0 de tools/gen_pcb.py)
# Dans le repère du STEP de la Discovery : D15 est en x = 6,0 et z = -22,95 ; le dessus des connecteurs
# Arduino est à y = 10,57 et le plastique des barrettes mâles du shield (2,54 mm) repose dessus.
SHIELD_AT = (6.0, 10.57 + 2.54, -22.95)
SHIELD_PARTS = (      # (début du nom dans l'export KiCad, nom dans le modèle, couleur)
    ("shield_discovery_PCB", "Shield_circuit", (0.08, 0.32, 0.22)),
    ("TerminalBlock", "Shield_borniers", (0.25, 0.65, 0.35)),
    ("CP_Radial", "Shield_condensateurs", (0.15, 0.30, 0.70)),
    ("CP_Elec", "Shield_condensateurs", (0.15, 0.30, 0.70)),
    ("IDC_Header", "Shield_embase_nappe", (0.12, 0.12, 0.12)),
    ("PinHeader", "Shield_barrettes", (0.12, 0.12, 0.12)),
    ("", "Shield_composants", (0.30, 0.30, 0.32)),
)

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
    # Bois : teck de 18 mm (planche approvisionnée par l'utilisateur, 14/12/2026). La planche du bas passe de 12 à 18 mm
    # en montant : son dessous reste à fleur du bas des panneaux fabriqués (demande de l'utilisateur), les saignées de
    # cablage.py la ramènent à Z t_b sous les pièces fixées aux panneaux.
    "t_bh": ("6", "teck de 18 mm (14/12/2026) : la planche du bas monte de 6 mm au-dessus de t_b (12 + 6 = 18), dessous à fleur des panneaux ; "
                  "entaillée sur toute la largeur là où la carte, l'ampli, le convertisseur, l'embase C8 et le tube de l'évent descendent"),
}

# Paramètres ajoutés à la fin de la feuille : saignées de la planche du bas et sortie audio de la carte (14/12/2026).
TAIL = [
    ("# Saignées de la planche du bas et sortie audio de la carte (variante, 14/12/2026)", None, ""),
    ("sg_av", "25", "saignée avant, sur toute la largeur (pas de découpe sélective, demande de l'utilisateur), ouverte sur le chant "
                    "avant de la planche et cachée par la façade : sa joue arrière, en Y ; fond à Z t_b (t_bh de profondeur) ; "
                    "loge le bas de la carte, le capuchon du bouton B1 et le câble audio derrière la carte"),
    ("sg_ar", "101.4", "saignée arrière, sur toute la largeur, ouverte sur le chant arrière et cachée par le dos : sa joue avant, en Y ; "
                       "fond à Z t_b ; 1 mm devant l'embase C8, loge aussi l'ampli et le convertisseur"),
    ("sg_ev_w", "27", "saignée de l'évent, dans la profondeur, d'une saignée à l'autre, centrée sur l'axe du tube (port_x) : sa largeur "
                      "en X ; fond à Z t_b ; 2 mm au moins entre le tube couché et le bois"),
    ("cn11_x", "175", "prise CN11 (sortie verte) de la carte, en X : POSITION SUPPOSÉE, absente du modèle de la carte [À RELEVER] ; "
                      "pas de fiche, le câble audio est soudé directement sur ses broches (choix de l'utilisateur du 14/12/2026)"),
    ("cn11_y", "=rec + glass_to_pcb + pcb_t + 3", "axe de la prise, en Y : 3 mm derrière la face composants du PCB, hauteur courante "
                                                  "d'une prise 3,5 mm [À RELEVER]"),
]

# Paramètres ajoutés par la variante, après pb_nut_h : bouton d'appui blanc posé sur le bouton B1 de la carte.
EXTRA = [
    ("cap_d", "10.8", "bouton d'appui imprimé (../bouton_poussoir, head_d) : Ø de la tête, 0,35 mm de jeu dans l'ouverture de 11,5"),
    ("cap_proud", "1", "bouton d'appui imprimé (proud) : saillie devant la façade, choix de l'utilisateur du 07/12/2026"),
    ("b1_depth", "2.5", "dessus du poussoir de B1 sous la face avant de la façade, relevé de l'utilisateur du 07/12/2026 "
                        "(3,11 dans le STEP de la carte) ; B1 est sur l'axe du perçage (pb_x, pb_z), exact selon l'utilisateur"),
    ("b1_d", "4.5", "Ø des poussoirs de B1 et B2, relevé de l'utilisateur du 07/12/2026 (4,63 dans le STEP de la carte)"),
    ("b2_dx", "-12.33", "poussoir de B2 (reset, noir) par rapport à B1, en X : entraxe et côté lus dans le STEP de la carte"),
    ("sw_size", "6", "interrupteurs tactiles B1 et B2 : corps carré, lu dans le STEP de la carte"),
    ("sw_h", "3.43", "interrupteurs tactiles : hauteur du corps au-dessus du PCB, lue dans le STEP de la carte"),
]
CAP_STEP = os.path.join(os.path.dirname(HERE), "bouton_poussoir", "bouton_poussoir.step")   # pièce envoyée à JLC3DP
# Titres de sections de la feuille Params réécrits : début du titre de la base -> titre de la variante.
HEADERS = {
    "# Bouton bleu B1": "# Bouton B1 de la carte : la façade est percée devant lui (variante)",
    "# Bouton marche/arrêt de façade": "# Bouton marche/arrêt : ouverture devant B1 (pb_x, pb_z, pb_hole) et bouton d'appui blanc (cap_d, cap_proud) ; "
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
    base.PARAMS = params + TAIL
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
    """Bouton d'appui blanc du bouton B1 de la carte, à la place du bouton de panneau de la base : la pièce
    envoyée à JLC3DP, lue dans ../bouton_poussoir/bouton_poussoir.step sans modification (tête, collerette
    derrière la façade, manchon emboîté sur le poussoir). Repère façade : z = 0 sur la face avant, z > 0 vers
    l'avant ; repère de la pièce : axe z, z = 0 au bas du manchon, dessus vers l'avant. Elle est posée de
    façon que son dessus dépasse de cap_proud ; les contrôles vérifient que le fond de son logement repose
    alors sur le poussoir de B1."""
    import hashlib
    import Part
    from FreeCAD import Vector as V
    if not os.path.exists(CAP_STEP):
        raise FileNotFoundError("Bouton d'appui : %s introuvable" % CAP_STEP)
    cap = Part.read(CAP_STEP)
    bb = cap.BoundBox
    if abs(bb.Center.x) > .01 or abs(bb.Center.y) > .01 or len(cap.Solids) != 1:
        raise ValueError("Bouton d'appui : le STEP n'est pas une pièce unique centrée sur l'axe z")
    cap.translate(V(0, 0, p["cap_proud"] - bb.ZMax))
    base.feat(doc, part, "Capuchon_B1", cap, (0.96, 0.96, 0.94))
    with open(CAP_STEP, "rb") as fh:
        sha = hashlib.sha256(fh.read()).hexdigest()
    part.addProperty('App::PropertyString', 'SourceSHA256').SourceSHA256 = sha
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'Bouton d’appui imprimé, tel qu’envoyé à JLC3DP : ../bouton_poussoir/bouton_poussoir.step importé sans modification '
        '(tête Ø10,8, collerette Ø14 derrière la façade, manchon Ø7,6 emboîté sur le poussoir de B1)')


def place_board_buttons(base, doc, p):
    """Boutons B1 (bleu) et B2 (reset, noir) de la carte. Le STEP de la carte les place 2,15 mm à côté du perçage
    de la façade et leur dessus 3,11 mm derrière sa face avant ; l'utilisateur a relevé B1 sur l'axe du perçage,
    dessus à 2,5 mm. Les deux interrupteurs du STEP (les faces les plus en avant de la carte) sont retirés de la
    carte, puis redessinés dans le repère façade : corps sw_size x sw_size x sw_h posé sur le PCB, poussoir Ø b1_d
    jusqu'à b1_depth sous la face avant, B2 décalé de b2_dx."""
    import Part
    import FreeCAD as App
    from FreeCAD import Vector as V
    doc.recompute()
    board = next(o for o in doc.Objects if o.Label.startswith("MB1248"))
    g = board.getGlobalPlacement()
    parent = g.multiply(board.Placement.inverse())            # repère du conteneur de la carte
    sh = board.Shape.copy()
    sh.Placement = g
    y_pcb = p["rec"] + p["glass_to_pcb"]                       # face avant du PCB principal
    front = sh.BoundBox.YMin
    tops = [v.Point for v in sh.Vertexes if v.Point.y < front + 0.01]
    xs = sorted(q.x for q in tops)
    split = max(range(1, len(xs)), key=lambda i: xs[i] - xs[i - 1])
    groups = [[q for q in tops if q.x < (xs[split - 1] + xs[split]) / 2], [q for q in tops if q.x >= (xs[split - 1] + xs[split]) / 2]]
    old = []
    for grp in groups:
        cx = (min(q.x for q in grp) + max(q.x for q in grp)) / 2
        cz = (min(q.z for q in grp) + max(q.z for q in grp)) / 2
        old.append((cx, cz))
    if len(old) != 2 or abs(abs(old[1][0] - old[0][0]) - abs(p["b2_dx"])) > .05 or abs(y_pcb - front - 10.06) > .05:
        raise ValueError("Boutons de la carte : B1 et B2 introuvables à l'avant du STEP (%s, avant à Y %.2f)" % (old, front))
    h = p["sw_size"] / 2 + 0.3
    cut = None
    for cx, cz in old:
        b = Part.makeBox(2 * h, y_pcb - (front - 0.1), 2 * h, V(cx - h, front - 0.1, cz - h))   # jusqu'à la face du PCB
        cut = b if cut is None else cut.fuse(b)
    new = sh.cut(cut)
    new.transformShape(parent.inverse().toMatrix(), True)
    board.Shape = new
    board.addProperty("App::PropertyString", "Retouche").Retouche = (
        "Interrupteurs B1 et B2 du STEP retirés (X %.2f et %.2f, Z %.2f) : redessinés dans Boutons_carte aux cotes relevées"
        % (old[0][0], old[1][0], old[0][1]))
    # Interrupteurs redessinés, dans le repère façade, sur l'axe du perçage.
    fac = doc.getObject("Repere_facade")
    part = base.container(doc, fac, "Boutons_carte", base.at(p["pb_x"], p["pb_z"], 0), {"Base.x": "Params.pb_x", "Base.y": "Params.pb_z"})
    z_pcb = -p["glass_to_pcb"]
    s2 = p["sw_size"] / 2
    for name, dx, color in (("B1", 0.0, (0.16, 0.36, 0.80)), ("B2", p["b2_dx"], (0.08, 0.08, 0.09))):
        body = Part.makeBox(p["sw_size"], p["sw_size"], p["sw_h"], V(dx - s2, -s2, z_pcb))
        plunger = Part.makeCylinder(p["b1_d"] / 2, -p["b1_depth"] - (z_pcb + p["sw_h"]), V(dx, 0, z_pcb + p["sw_h"]))
        base.feat(doc, part, name + "_corps", body, (0.55, 0.56, 0.58))
        base.feat(doc, part, name + "_poussoir", plunger, color)
    part.addProperty('App::PropertyString', 'Fidelite').Fidelite = (
        'B1 sur l’axe du perçage de la façade et dessus de son poussoir 2,5 mm sous sa face avant (relevés de l’utilisateur) ; '
        'corps 6 x 6 x 3,43 et entraxe B1-B2 de 12,33 lus dans le STEP de la carte')
    doc.recompute()
    return old


def build_jlcpcb(base, doc):
    """Façade et dos tels que fabriqués par JLCPCB : les cartes KiCad de ../facades_pcb, exportées en
    STEP par kicad-cli (FR4, cuivre, vernis, sérigraphie), posées sur les panneaux du modèle, qui sont
    masqués. Face « dessus » du circuit à l'extérieur ; le dos est vu de derrière (tourné de 180°).
    Calage : contour du FR4 sur celui du panneau, FR4 centré dans l'épaisseur ; variant_checks()
    vérifie que contour et découpes coïncident. Sans kicad-cli, les panneaux simples restent visibles."""
    import FreeCAD as App
    import Import
    import Part
    V = App.Vector
    exe = shutil.which("kicad-cli") or (KICAD_CLI if os.path.exists(KICAD_CLI) else None)
    if exe is None:
        print("kicad-cli introuvable : panneaux JLCPCB non insérés, panneaux simples affichés", flush=True)
        return
    turn = {"Facade": App.Rotation(V(1, 0, 0), 90),
            "Dos": App.Rotation(V(0, 0, 1), 180).multiply(App.Rotation(V(1, 0, 0), 90))}
    tmp = tempfile.mkdtemp(prefix="compact_pcb_")
    try:
        for panel, board in PCB_BOARDS:
            step, pcb = os.path.join(tmp, board + ".step"), os.path.join(tmp, board + ".kicad_pcb")
            shutil.copy2(os.path.join(PCB_DIR, board + ".kicad_pcb"), pcb)      # kicad-cli écrit un .kicad_prl à côté de la carte
            subprocess.run([exe, "pcb", "export", "step", "--no-components", "--include-tracks", "--include-pads",
                            "--include-zones", "--include-silkscreen", "--include-soldermask", "-f", "-o", step, pcb],
                           check=True, capture_output=True)
            src = App.newDocument("PCB_" + board)
            layers = {}
            try:
                Import.insert(step, src.Name)
                for o in src.Objects:
                    if o.TypeId == "Part::Feature" and not o.Shape.isNull():
                        s = o.Shape.copy()
                        s.Placement = o.getGlobalPlacement()
                        layers.setdefault(o.Label[len(board) + 1:].rstrip("0123456789"), []).append(s)
            finally:
                App.closeDocument(src.Name)
            if set(layers) - set(PCB_LAYERS) or "PCB" not in layers:
                raise RuntimeError("%s : couches inattendues dans l'export KiCad : %s" % (board, sorted(layers)))
            rot = App.Placement(V(), turn[panel])
            fr4 = layers["PCB"][0].copy()
            fr4.Placement = rot.multiply(fr4.Placement)
            have, want = fr4.BoundBox, doc.getObject(panel).Shape.BoundBox
            place = App.Placement(V(want.XMin - have.XMin, want.Center.y - have.Center.y, want.ZMin - have.ZMin), App.Rotation()).multiply(rot)
            part = base.container(doc, None, panel + "_JLCPCB", base.at(0, 0, 0), {})
            part.addProperty("App::PropertyString", "Source").Source = (
                "facades_pcb/%s.kicad_pcb, exporté par kicad-cli (STEP : FR4, cuivre, vernis, sérigraphie) ; "
                "Gerber envoyés à JLCPCB : facades_pcb/jlcpcb/%s.zip" % (board, board))
            for layer, shapes in sorted(layers.items()):
                name, color = PCB_LAYERS[layer]
                shape = Part.makeCompound(shapes) if len(shapes) > 1 else shapes[0].copy()
                shape.Placement = place.multiply(shape.Placement)
                base.feat(doc, part, "%s_JLCPCB_%s" % (panel, name), shape, color)
            doc.getObject(panel).Visibility = False
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def build_shield(base, doc):
    """Shield de la Discovery, tel que dessiné dans KiCad (hardware/shield_discovery), exporté en STEP avec
    ses composants et posé sur les connecteurs Arduino de la carte. Il est rangé dans le conteneur de la
    Discovery : il la suit, et le contrôle des collisions le compare à tout le reste du boîtier, pas à la
    carte elle-même (ses barrettes entrent dans les connecteurs)."""
    import FreeCAD as App
    import Import
    import Part
    V = App.Vector
    exe = shutil.which("kicad-cli") or (KICAD_CLI if os.path.exists(KICAD_CLI) else None)
    if exe is None or not os.path.exists(SHIELD_PCB):
        print("Shield non inséré : kicad-cli ou %s introuvable" % SHIELD_PCB, flush=True)
        return None
    tmp = tempfile.mkdtemp(prefix="compact_shield_")
    try:
        step, pcb = os.path.join(tmp, "shield.step"), os.path.join(tmp, "shield_discovery.kicad_pcb")
        shutil.copy2(SHIELD_PCB, pcb)      # kicad-cli écrit un .kicad_prl à côté de la carte
        subprocess.run([exe, "pcb", "export", "step", "--user-origin", SHIELD_ORIGIN, "--subst-models", "-f", "-o", step, pcb],
                       check=True, capture_output=True)
        src = App.newDocument("Shield_source")
        groups = {}
        try:
            Import.insert(step, src.Name)
            for o in src.Objects:
                if o.TypeId == "Part::Feature" and not o.Shape.isNull() and o.Shape.Volume > 0:
                    s = o.Shape.copy()
                    s.Placement = o.getGlobalPlacement()
                    name = next(n for prefix, n, _ in SHIELD_PARTS if o.Label.startswith(prefix))
                    groups.setdefault(name, []).append(s)
        finally:
            App.closeDocument(src.Name)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if "Shield_circuit" not in groups:
        raise RuntimeError("Shield : circuit absent de l'export KiCad")
    # Export KiCad : x = u, y = -v, z = épaisseur. Discovery : y = profondeur, z = v. D'où un quart de tour autour de X.
    part = base.container(doc, doc.getObject("Disco_carte"), "Shield", App.Placement(V(*SHIELD_AT), App.Rotation(V(1, 0, 0), -90)), {})
    part.addProperty("App::PropertyString", "Source").Source = (
        "hardware/shield_discovery/shield_discovery.kicad_pcb, exporté par kicad-cli avec les modèles 3D de ses composants")
    for _, name, color in SHIELD_PARTS:
        if name in groups:
            shapes = groups[name]
            base.feat(doc, part, name, Part.makeCompound(shapes) if len(shapes) > 1 else shapes[0], color)
    return part


def shield_report(comps):
    """Encombrement du shield et jeu avec les éléments les plus proches du boîtier (hors Discovery, qui le porte)."""
    shield = [s for n, (s, _, k) in comps.items() if n.startswith("Shield_")]
    if not shield:
        return ["Shield de la Discovery : non inséré"]
    near = {}
    for n, (s, _, k) in comps.items():
        if k not in ("Disco", "Visserie", "Visserie_facade", "Cales_ecran", "Cablage"):
            d = min(a.distToShape(s)[0] for a in shield)
            near[k] = min(d, near.get(k, 1e9))
    box = shield[0].BoundBox
    for s in shield[1:]:
        box = box.united(s.BoundBox)
    closest = sorted(near.items(), key=lambda kv: kv[1])[:4]
    return ["Shield de la Discovery (carte envoyée en fabrication, routage repris à la main le 08/12/2026) : %.1f x %.1f mm, "
            "%.1f mm d'épaisseur avec borniers et barrettes (Y %.1f à %.1f) ; "
            "éléments les plus proches : %s" % (box.XLength, box.ZLength, box.YLength, box.YMin, box.YMax,
                                               ", ".join("%s à %.1f mm" % (k, d) for k, d in closest))]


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
    cablage.cut_grooves(base, doc, p)
    facade, _ = base.build_facade(doc, p)
    dos, _ = base.build_dos(doc, p)
    base.build_components(doc, p)
    place_board_buttons(base, doc, p)
    build_shield(base, doc)
    doc.recompute()
    build_jlcpcb(base, doc)
    doc.recompute()
    lengths = cablage.build_cabling(base, doc, p)
    doc.recompute()
    bodies = wood + [facade, dos]
    comps = base.walk_solids(doc.getObject("Composants"))
    report = report_lines(base, p) + base.debit(p) + shield_report(comps) + cabling_lines(doc, lengths)
    bad = [o.Name for o in doc.Objects if "Invalid" in o.State or "Error" in o.State]
    report += ["ERREUR de recalcul : " + ", ".join(bad)] if bad else []
    report += base.check(bodies, comps) or ["Aucune collision détectée"]
    low = [n for n, (sh, _, k) in comps.items() if k in ("Visserie", "Visserie_facade") and sh.BoundBox.ZMin < -p["t_bs"] - 0.01]
    report += ["VIS QUI DÉPASSENT DESSOUS : " + ", ".join(low)] if low else ["Aucune vis ne dépasse sous le boîtier"]
    return doc, p, bodies, comps, report


def cabling_lines(doc, lengths):
    """Rapport du câblage : liaisons, pièces reliées et longueur de chaque fil ou de la nappe (tracé du modèle)."""
    lines = []
    for lk in doc.getObject("Cablage").Group:
        parts = [o.Name for o in lk.Group if o.Name in lengths]
        lines.append("Câblage %s : %s ; %s" % (lk.Name, lk.Note, ", ".join("%s %d mm" % (n, lengths[n]) for n in parts) or "fiche"))
    return lines


def report_lines(base, p):
    """Rapport de construction de la variante."""
    xy = lambda pts: " ; ".join("%.1f / %.2f" % (x, z) for x, z in pts)
    jeux = base.port_clearances(p)
    ps = base.panel_screws(p)
    return [
        "Boîtier : L %.1f x P %.0f x H %.0f mm (teck de %.0f, panneaux %g) ; volume ≈ %.1f L ; avec les pieds, hauteur %.0f mm ; "
        "planche du bas de %.0f mm, de Z %g à %g : les panneaux s'arrêtent %.1f mm au-dessus du dessous du boîtier"
        % (p["larg"], p["prof"], p["haut"] + p["t_bs"], p["t_w"], p["t_d"], p["larg"] * p["prof"] * (p["haut"] + p["t_bs"]) / 1e6,
           p["haut"] + p["t_bs"] + p["foot_h"], p["t_b"] + p["t_bs"] + p["t_bh"], -p["t_bs"], p["t_b"] + p["t_bh"], p["gap"] + p["t_bs"]),
        "Saignées de la planche du bas, %g mm de profondeur (fond à Z %g, %g mm de bois dessous), toutes débouchantes : avant et arrière "
        "sur toute la largeur, de Y %.1f (chant) à %.1f et de Y %.1f à %.1f (chant) ; évent dans la profondeur, de l'une à l'autre, "
        "X %.1f à %.1f. Pas de fiche jack : sortie CN11 (supposée en X %.0f) soudée directement sur la prise de la carte"
        % (p["t_bh"], p["t_b"], p["t_b"] + p["t_bs"], p["rec"] + p["t_d"], p["sg_av"], p["sg_ar"], p["Dw"] - p["rec"] - p["t_d"],
           p["port_x"] - p["sg_ev_w"] / 2, p["port_x"] + p["sg_ev_w"] / 2, p["cn11_x"]),
        "Écran : centre X %.1f, Z %.1f ; HP : X %.1f, Z %.1f ; bois visible %.0f mm (côtés et dessus), panneaux à fleur du dessous ; "
        "façade visible au-dessus du verre %.1f mm, au-dessus de la grille %.1f mm"
        % (p["win_xc"], p["win_z"], p["spk_x"], p["spk_z"], p["t_w"] - p["rb"], p["haut"] - p["t_w"] + p["rb"] - p["win_z1"],
           p["haut"] - p["t_w"] + p["rb"] - p["spk_z"] - p["grille_cut"] / 2),
        "Bouton marche/arrêt : bouton B1 de la carte, à travers une ouverture Ø%.1f de la façade en X %.1f, Z %.1f ; bouton d'appui blanc "
        "imprimé (STEP envoyé à JLC3DP), tête Ø%.1f en saillie de %.1f mm ; B1 sur l'axe, dessus de son poussoir %.1f mm sous la face avant, "
        "B2 en X %.2f ; plus de bouton de panneau"
        % (p["pb_hole"], p["pb_x"], p["pb_z"], p["cap_d"], p["cap_proud"], p["b1_depth"], p["pb_x"] + p["b2_dx"]),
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
        "Panneaux : %d vis à bois Ø3 x %.0f chacun (%g mm dans le teck), en X %s et Z %s ; onglets à 45° du dessus et des côtés, "
        "du coin extérieur (Z %.1f) au coin intérieur (Z %.1f), vis de coin du haut dans leur plan ; joints en X %.1f et %.1f (côtés / planche du bas)"
        % (len(ps), p["panel_screw"], p["panel_screw"] - p["t_d"], " / ".join("%.2f" % x for x in sorted({x for x, _ in ps})),
           " / ".join("%.1f" % z for z in sorted({z for _, z in ps})), p["haut"], p["haut"] - p["t_w"], p["t_w"], p["larg"] - p["t_w"]),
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

    # Ouverture de la façade devant le bouton B1 de la carte, bouton d'appui blanc.
    cap, facade = S('Capuchon_B1'), doc.Facade.Shape
    boards = [s for _, s in group('Disco')]

    def hole(r):
        return Part.makeCylinder(r, p['t_d'] + 2, V(p['btn_x'], p['rec'] - 1, p['btn_z']), V(0, 1, 0)).common(facade).Volume < .001
    require(near(p['pb_hole'], 11.5) and near(p['pb_x'], p['btn_x']) and near(p['pb_z'], p['btn_z']) and hole(p['pb_hole'] / 2 - .02)
            and not hole(p['pb_hole'] / 2 + .3), 'Bouton : ouverture Ø11,5 de la façade sur l’axe du bouton B1 de la carte')
    require(not [n for n in ('Bouton_corps', 'Bouton_ecrou', 'Bouton_poussoir', 'Bouton_broches') if n in comps or doc.getObject(n)],
            'Bouton : bouton de panneau supprimé')
    # Boutons de la carte redessinés : B1 sur l'axe du perçage, dessus à b1_depth sous la face avant, B2 à b2_dx.
    b1, b2 = S('B1_poussoir'), S('B2_poussoir')
    y_top = p['rec'] + p['b1_depth']
    b1b, b2b = b1.BoundBox, b2.BoundBox
    require(near(b1b.Center.x, p['pb_x']) and near(b1b.Center.z, p['pb_z']) and near(b1b.YMin, y_top) and near(b1b.XLength, p['b1_d'])
            and near(b2b.Center.x, p['pb_x'] + p['b2_dx']) and near(b2b.Center.z, p['pb_z']) and near(b2b.YMin, y_top),
            'Boutons de la carte : B1 sur l’axe du perçage (X %.2f, Z %.2f), dessus de son poussoir Ø%g à %g mm sous la face avant ; '
            'B2 à %g mm en X' % (p['pb_x'], p['pb_z'], p['b1_d'], p['b1_depth'], p['b2_dx']))
    board = next(sh for n, sh in group('Disco') if doc.getObject(n).Label.startswith('MB1248'))
    y_pcb = p['rec'] + p['glass_to_pcb']
    zone = Part.makeBox(40, y_pcb - 0.05 - (p['rec'] + p['t_d']), 14, V(p['pb_x'] - 31, p['rec'] + p['t_d'], p['pb_z'] - 7))
    leftover = board.common(zone).Volume
    switches = [sh for n, sh in group('Boutons_carte')]
    seated = all(abs(sh.BoundBox.YMax - y_pcb) < .01 for sh in switches if sh.BoundBox.YMax > y_pcb - 1)
    require(leftover < .01 and seated and all(sh.common(board).Volume < .01 for sh in switches),
            'Boutons de la carte : interrupteurs du STEP retirés de la carte, B1 et B2 posés sur la face avant du PCB')
    # Bouton d'appui : la pièce envoyée à JLC3DP, posée sur B1, dans l'ouverture sans toucher la façade.
    cap_b1 = cap.distToShape(b1)[0]
    cap_face = cap.distToShape(facade)[0]
    cap_b2 = cap.distToShape(b2)[0]
    floor = cap.common(Part.makeCylinder(p['b1_d'] / 2 - .3, 1, V(p['pb_x'], y_top - 1, p['pb_z']), V(0, 1, 0))).Volume
    import hashlib
    with open(CAP_STEP, 'rb') as fh:
        sha = hashlib.sha256(fh.read()).hexdigest()
    require(sha == doc.getObject('Bouton_facade').SourceSHA256 and len(cap.Solids) == 1,
            'Bouton : pièce imprimée lue telle quelle dans ../bouton_poussoir/bouton_poussoir.step (empreinte conservée)')
    require(cap.common(facade).Volume < .001 and cap.common(b1).Volume < .001 and cap_b1 < .01 and floor > 1
            and all(cap.common(sh).Volume < .001 for sh in boards) and cap_face >= .3 and cap_b2 >= 1
            and (p['pb_hole'] - p['cap_d']) / 2 >= .2,
            'Bouton : pièce imprimée emboîtée sur B1, fond du logement sur le poussoir, sans toucher la façade (%.2f mm au plus près) '
            'ni B2 (%.1f mm)' % (cap_face, cap_b2))
    cap_gap = cap_b1
    color = doc.getObject('Capuchon_B1').Couleur
    require(near(facade.BoundBox.YMin - cap.BoundBox.YMin, p['cap_proud']) and p['cap_proud'] >= 1 and min(color[:3]) > .85,
            'Bouton : bouton d’appui blanc, en saillie de %g mm devant la façade' % p['cap_proud'])

    # Panneaux JLCPCB : le FR4 des cartes KiCad couvre exactement la façade et le dos du modèle.
    pcb = {}
    for panel in ('Facade', 'Dos'):
        fr4 = doc.getObject(panel + '_JLCPCB_FR4')
        if fr4 is None:
            errors.append('%s : circuit JLCPCB absent du document (kicad-cli introuvable à la construction ?)' % panel)
            continue
        a, b = fr4.Shape, doc.getObject(panel).Shape
        t_pcb, t_model = a.BoundBox.YLength, b.BoundBox.YLength
        area, model_area, overlap = a.Volume / t_pcb, b.Volume / t_model, a.common(b).Volume / t_pcb
        pcb[panel] = {'surface_FR4_mm2': round(area, 2), 'surface_panneau_modele_mm2': round(model_area, 2),
                      'surface_hors_panneau_mm2': round(area - overlap, 3)}
        require(abs(area - model_area) < .5 and area - overlap < .5 and not doc.getObject(panel).Visibility,
                '%s : contour et découpes du circuit JLCPCB superposés au panneau du modèle (écart %.3f mm²), panneau simple masqué'
                % (panel, max(abs(area - model_area), area - overlap)))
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
    # Teck de 18 mm, saignées, sortie audio, nappe et fils (14/12/2026).
    ok, ko, cab = cablage.checks(doc, base, p, comps)
    passed += ok
    errors += ko
    measures = {'cablage': cab, 'bouton': {'ouverture_mm': {'x': round(p['pb_x'], 3), 'z': round(p['pb_z'], 3), 'diametre': p['pb_hole']},
                           'jeu_radial_capuchon_mm': (p['pb_hole'] - p['cap_d']) / 2, 'capuchon_au_dessus_de_B1_mm': round(cap_gap, 2),
                           'ouverture_aux_vis_de_facade_mm': round(screw_gap, 2), 'ouverture_a_la_fenetre_et_au_bas_mm': round(edge_gap, 2)},
                'emprises_qui_se_recouvrent_au_dos': stacked,
                'ecarts_mini_entre_les_autres_emprises_du_dos_mm': {k: round(v, 2) for k, v in apart[:6]},
                'esp32_pcb_au_dessus_des_modules_enjambes_mm': round(board_gap, 2), 'esp32_entretoises_aux_modules_enjambes_mm': round(standoff_gap, 2),
                'secteur_a_esp32_mm': round(mains_gap, 2), 'convertisseur_sous_irm_mm': round(irm.ZMin - dc.ZMax, 2),
                'entraxe_convertisseur_mm': e_dc, 'vis_du_dos_aux_pieces_exterieures_mm': round(outside_gap, 2),
                'panneaux_JLCPCB': pcb}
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
    result['avertissements'].insert(0, 'Bouton d’appui du bouton B1 : pièce imprimée dessinée telle qu’envoyée à JLC3DP. Avec %.2f mm de jeu radial '
                                    'dans l’ouverture de Ø%g, le centrage de B1 derrière la façade compte ; sa position vient du relevé de '
                                    'l’utilisateur, pas du STEP de la carte.'
                                    % ((p['pb_hole'] - p['cap_d']) / 2, p['pb_hole']))
    result['avertissements'] += measures['cablage'].pop('avertissements', [])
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
