#!/usr/bin/env python3
"""Circuit imprimé du shield de la Discovery : placement, contour, pistes de puissance, sérigraphie.

À lancer avec le Python de KiCad (module pcbnew) :
  <python de KiCad> gen_pcb.py <dossier du projet> [--no-power]

Lit <dossier>/build/shield_discovery.net (netlist exportée du schéma par kicad-cli) : composants,
empreintes et réseaux viennent donc du schéma. Écrit shield_discovery.kicad_pcb (non routé, sauf
les pistes de puissance) et shield_discovery.kicad_pro (classes de pistes et règles).

Repère du shield (u, v) en mm, vu du dessus (côté composants, celui qui tourne le dos à la
Discovery) : origine au centre de la broche D15/SCL, u vers D0, v vers la rangée CN8/CN9.
C'est la vue de la figure 5 du manuel UM2411 (connecteurs Arduino de la Discovery).
"""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pcbnew
import netlist

NAME = "shield_discovery"
FPDIR = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/"
X0, Y0 = 120.0, 70.0          # position de l'origine (u, v) dans la page KiCad

# Contour : gabarit Uno, raccourci à droite (prise Ethernet de la Discovery), prolongé de 1,7 mm en bas
U_MIN, U_MAX, V_MIN, V_MAX = -19.1, 46.6, -2.6, 52.6
NOTCH_U, NOTCH_V0, NOTCH_V1 = 43.6, 5.8, 44.3      # retrait du bord droit entre les deux rangées
R_CORNER = 1.5

mm = pcbnew.FromMM
def P(u, v):
    return pcbnew.VECTOR2I(mm(X0 + u), mm(Y0 + v))

# ------------------------------------------------------------------ placement
# réf : (u, v, angle, face) ; pour les barrettes : positions imposées de la broche 1 et de la dernière
HEADERS = {
    "J6": ((22.86, 0.0), (0.0, 0.0)),            # CN5 : broche 1 = D8 … broche 10 = D15
    "J7": ((44.704, 0.0), (26.924, 0.0)),        # CN6 : broche 1 = D0 … broche 8 = D7
    "J8": ((9.144, 48.26), (26.924, 48.26)),     # CN8 : broche 1 = NC … broche 8 = VIN
    "J9": ((32.004, 48.26), (44.704, 48.26)),    # CN9 : A0 … A5
}
VT = 42.0     # rangée des borniers, entrée des fils vers le bas (+v)
RV = 2.6      # résistances série, debout sous leur broche Arduino : pastille 2 (côté Discovery) en haut
PLACE = {
    # quatre borniers au pas de 5,08 mm, pastille 1 (+) à gauche ; J3 (5 V) est écarté des trois autres
    "J3": (0.94, VT, 0), "J1": (12.6, VT, 0), "J2": (23.96, VT, 0), "J4": (35.32, VT, 0),
    # nappe ESP32 : embase droite, broche 1 en bas à droite du champ de broches, détrompeur côté droit
    "J5": (-9.52, 23.5, 180),
    # résistances série, chacune sous sa broche : une liaison de 0,5 mm côté Discovery, sans changement de couche
    "R10": (10.16, RV, 90), "R12": (12.70, RV, 90), "R11": (15.24, RV, 90), "R13": (17.78, RV, 90),
    "R15": (26.924, RV, 90), "R14": (37.084, RV, 90), "R18": (39.624, RV, 90), "R16": (42.164, RV, 90), "R17": (44.704, RV, 90),
    # 12 V
    "Q1": (29.0, 33.0, 0), "D1": (14.75, 33.9, 0), "C1": (17.4, 24.0, 0), "TP1": (21.6, 29.2, 0),
    "R1": (26.0, 24.4, 0), "C2": (26.0, 26.5, 0), "C3": (29.5, 26.5, 180), "R2": (29.5, 24.4, 0),
    "Q2": (32.6, 21.4, 180), "R4": (36.6, 22.35, 0), "R3": (36.6, 20.0, 180),
    "R5": (38.4, 30.4, 0), "LED1": (39.86, 33.4, 90), "TP2": (38.6, 27.0, 0),
    # 5 V et 3,3 V
    "D2": (6.8, 33.9, 0), "C4": (5.0, 25.7, 0), "TP3": (0.94, 20.4, 0),
    "D3": (-0.5, 31.2, 0), "U1": (-7.0, 36.7, 180), "C5": (-6.5, 31.9, 180),
    "C6": (-8.9, 41.6, 0), "C7": (-15.3, 36.0, 270), "TP4": (-17.0, 43.5, 0), "TP5": (-17.0, 47.5, 0),
}

# positions attendues de quelques pastilles (contrôle des orientations)
EXPECT_PADS = {
    ("Q1", 1): (26.525, 31.095), ("Q1", 4): (26.525, 34.905), ("Q1", 5): (31.475, 34.905),
    ("C1", 1): (14.7, 24.0), ("C1", 2): (20.1, 24.0), ("C4", 1): (2.3, 25.7), ("C7", 1): (-15.3, 33.3), ("C7", 2): (-15.3, 38.7),
    ("D1", 1): (12.6, 33.9), ("D2", 1): (4.65, 33.9), ("D3", 1): (-2.5, 31.2), ("D3", 2): (1.5, 31.2),
    ("U1", 3): (-3.85, 34.4), ("U1", 1): (-3.85, 39.0), ("C5", 1): (-5.55, 31.9), ("C6", 1): (-10.375, 41.6),
    ("LED1", 2): (39.86, 32.4625), ("C3", 1): (30.45, 26.5), ("R1", 1): (25.0875, 24.4),
    ("R10", 1): (10.16, 3.5125), ("R10", 2): (10.16, 1.6875), ("R17", 2): (44.704, 1.6875),
    ("J5", 1): (-9.52, 23.5), ("J5", 3): (-9.52, 20.96), ("J5", 2): (-12.06, 23.5), ("J5", 13): (-9.52, 8.26),
}

# pistes posées à la main (face du dessus) : (réseau, largeur, [points (u, v)])
def power_tracks():
    S = [(26.525, 31.095), (26.525, 32.365), (26.525, 33.635)]
    D = [(31.475, 31.095), (31.475, 32.365), (31.475, 33.635), (31.475, 34.905)]
    t = []
    # +12V : J1+ et J2+ montent, liaison à v = 29,2, colonne de J2+ jusqu'aux composants de grille, C1
    t += [("+12V", 2.0, [(12.6, VT), (12.6, 29.2), (23.96, 29.2)]),
          ("+12V", 2.0, [(23.96, VT), (23.96, 24.4)]),
          ("+12V", 1.0, [(23.96, 24.4), (25.0875, 24.4)]), ("+12V", 1.0, [(23.96, 26.5), (25.05, 26.5)]),
          ("+12V", 1.5, [(14.7, 29.2), (14.7, 24.0)])]
    for u, v in S:
        t.append(("+12V", 0.6, [(23.96, v), (u, v)]))
    # +12V_AMP : colonne de J4+
    t += [("/+12V_AMP", 2.0, [(35.32, VT), (35.32, 26.5)]),
          ("/+12V_AMP", 1.0, [(35.32, 26.5), (30.45, 26.5)]),
          ("/+12V_AMP", 1.0, [(35.32, 30.4), (36.9375, 30.4)]),
          ("/+12V_AMP", 1.0, [(35.32, 27.0), (38.6, 27.0)])]
    for u, v in D:
        t.append(("/+12V_AMP", 0.6, [(u, v), (35.32, v)]))
    # +5V : J3+ monte vers D2, D3, C4 et TP3 ; J3+ rejoint la broche +5V de CN8 entre borniers et barrette
    t += [("+5V", 1.5, [(0.94, VT), (0.94, 20.4)]),
          ("+5V", 1.5, [(0.94, VT), (0.94, 45.4), (19.304, 45.4), (19.304, 48.26)]),
          ("+5V", 1.0, [(0.94, 33.9), (4.65, 33.9)]), ("+5V", 1.0, [(0.94, 25.7), (2.3, 25.7)]), ("+5V", 1.0, [(0.94, 31.2), (1.5, 31.2)])]
    # VREG_IN : cathode de D3, entrée de U1, C5
    t += [("/VREG_IN", 1.0, [(-2.5, 31.2), (-3.2, 31.2), (-3.2, 34.4), (-3.85, 34.4)]), ("/VREG_IN", 0.8, [(-5.55, 31.9), (-3.2, 31.9)])]
    # +3V3_ESP : broche de sortie et languette de U1, broches 1 et 3 de J5, C6, C7
    t += [("/+3V3_ESP", 2.0, [(-3.85, 36.7), (-10.15, 36.7)]),
          ("/+3V3_ESP", 1.0, [(-10.15, 36.7), (-10.15, 27.0), (-9.52, 27.0), (-9.52, 20.96)]),
          ("/+3V3_ESP", 1.0, [(-10.15, 33.3), (-15.3, 33.3)]),
          ("/+3V3_ESP", 1.0, [(-10.15, 36.7), (-10.15, 41.6)])]
    # côté Discovery des résistances série : de la broche à la pastille du haut
    for ref, (u, v, _) in PLACE.items():
        if ref in SERIES:
            t.append((SERIES[ref], 0.3, [(u, 0.0), (u, v - 0.9125)]))
    return t

# résistance série -> réseau côté Discovery
SERIES = {"R10": "/D13_SCK", "R12": "/D12_MISO", "R11": "/D11_MOSI", "R13": "/D10_CS", "R15": "/D7_RST",
          "R14": "/D3_RDY", "R18": "/D2_BOOT", "R16": "/D1_TX", "R17": "/D0_RX"}

SILK = [
    # (texte, u, v, taille) : dessus
    ("+ 12V IN -", 15.14, 51.1, 1.0), ("+ 12V>5V -", 26.5, 51.1, 1.0), ("+ 12V AMP -", 37.86, 51.1, 1.0), ("+ 5V IN -", 3.48, 51.1, 1.0),
    ("TUNER 1975", -10.2, 46.6, 1.1), ("SHIELD V1.0", -10.2, 48.8, 1.1), ("ESP32 AUDIO KIT", -10.8, 1.3, 1.0),
]

# Nom de chaque broche de J5 sur l'ESP32-Audio-Kit (sérigraphie de sa barrette 2x7). Broche 1 : le 3V3 du coin de
# la carte ; impaires = rangée du bord de l'Audio Kit, paires = rangée intérieure (voir gen_sch.py).
J5_NAMES = {1: "3V3", 3: "3V3", 5: "RX0", 7: "TX0", 9: "RST", 11: "IO0", 13: "GND",
            2: "GND", 4: "IO5", 6: "IO18", 8: "IO23", 10: "IO19", 12: "IO22", 14: "IO21"}

# position des repères sur la sérigraphie : (u, v, angle). Les autres gardent la position de la bibliothèque.
REFPOS = {
    "R10": (10.16, 5.9, 90), "R12": (12.70, 5.9, 90), "R11": (15.24, 5.9, 90), "R13": (17.78, 5.9, 90), "R15": (26.924, 5.9, 90),
    "R14": (37.084, 5.9, 90), "R18": (39.624, 5.9, 90), "R16": (42.164, 5.9, 90), "R17": (44.5, -1.75, 0),
    "R1": (26.0, 22.9, 0), "R2": (29.5, 22.9, 0), "C2": (26.0, 28.0, 0), "C3": (29.5, 28.0, 0),
    "Q2": (32.6, 19.2, 0), "R3": (39.5, 20.0, 0), "R4": (39.5, 22.35, 0), "R5": (41.7, 30.4, 0), "LED1": (41.7, 33.6, 90),
    "D1": (19.5, 33.3, 0), "D2": (6.8, 31.0, 0), "D3": (-0.5, 28.9, 0), "C5": (-6.5, 30.3, 0),
    "U1": (-7.0, 36.7, 0), "C6": (-8.9, 43.2, 0), "C7": (-15.3, 36.0, 0), "TP1": (21.6, 31.1, 0),
    "J1": (15.14, 39.0, 0), "J2": (26.5, 39.0, 0), "J4": (37.86, 39.0, 0), "J3": (3.48, 39.0, 0),
    "J5": (-17.6, 3.4, 0), "J6": (11.4, 2.3, 0), "J7": (35.8, 2.3, 0), "J8": (18.0, 45.9, 0), "J9": (38.4, 45.9, 0),
}


# ------------------------------------------------------------------ gabarit de vérification (couche Cmts.User)
# Repères de la Discovery autour du shield, dans le repère (u, v). Relevés sur la figure 5 du manuel UM2411
# (1 mm près) et sur mechanical/STM32H747I-DISCO.step : ce sont eux que le gabarit papier sert à vérifier.
DISCO_OUTLINE = (-69.5, -21.05, 57.5, 66.95)          # carte de 127 x 88 mm
DISCO_MARKS = [
    ("ETHERNET CN7", 44.8, 7.0, 59.5, 24.3), ("RCA CN3", 32.2, -24.5, 47.0, -8.7), ("JP2 JP5", -14.8, 37.6, -9.5, 45.2),
    ("CN13", 30.0, 56.3, 39.6, 63.7), ("JACK CN11", -9.5, 48.9, 1.0, 67.4), ("JACK CN10", -21.6, 48.9, -11.6, 67.4),
    ("MCU U6", -25.3, 10.0, -11.6, 24.0), ("JP6", -28.5, 38.3, -23.8, 50.5), ("USB CN1", -51.7, -21.3, -44.4, -17.1),
    ("USB CN2", 16.9, -19.7, 24.3, -15.0), ("USB CN14", 4.2, 65.8, 11.1, 67.9),
]
PIN_NAMES = {
    "J6": ["D8", "D9", "D10", "D11", "D12", "D13", "GND", "AVDD", "D14", "D15"],
    "J7": ["D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7"],
    "J8": ["NC", "IOREF", "NRST", "3V3", "5V", "GND", "GND", "VIN"],
    "J9": ["A0", "A1", "A2", "A3", "A4", "A5"],
}
BODIES = {   # corps des connecteurs, par rapport à la pastille 1 : (du0, dv0, du1, dv1)
    "J1": (-2.54, -5.2, 7.62, 4.6), "J2": (-2.54, -5.2, 7.62, 4.6), "J4": (-2.54, -5.2, 7.62, 4.6), "J3": (-2.54, -5.2, 7.62, 4.6),
}
TB_NAMES = {"J1": "J1  12V IN", "J2": "J2  12V>5V", "J4": "J4  12V AMP", "J3": "J3  5V IN"}


def add_template(board, fps):
    L = pcbnew.Cmts_User

    def line(a, b, w=0.15, dash=False):
        if dash:      # pointillés tracés tiret par tiret : rendu identique à l'écran, en PDF et à l'impression
            n = max(1, int(round(((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) ** 0.5 / 3.0)))
            for k in range(n):
                t0, t1 = k / n, (k + 0.6) / n
                line((a[0] + (b[0] - a[0]) * t0, a[1] + (b[1] - a[1]) * t0), (a[0] + (b[0] - a[0]) * t1, a[1] + (b[1] - a[1]) * t1), w)
            return
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetLayer(L); s.SetWidth(mm(w))
        board.Add(s)

    def rect(u0, v0, u1, v1, w=0.15, dash=False):
        for a, b in (((u0, v0), (u1, v0)), ((u1, v0), (u1, v1)), ((u1, v1), (u0, v1)), ((u0, v1), (u0, v0))):
            line(a, b, w, dash)

    def circle(u, v, r, w=0.15):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_CIRCLE)
        s.SetCenter(P(u, v)); s.SetEnd(P(u + r, v)); s.SetLayer(L); s.SetWidth(mm(w))
        board.Add(s)

    def text(txt, u, v, size=1.0, angle=0, just=None):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(txt); t.SetPosition(P(u, v)); t.SetLayer(L)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(max(0.12, size * 0.14)))
        t.SetTextAngleDegrees(angle)
        if just == "left":
            t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
        elif just == "right":
            t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_RIGHT)
        board.Add(t)

    # contour du shield en trait épais (le contour de fabrication, Edge.Cuts, est trop fin sur le papier)
    for a, b in (((U_MIN + 1.5, V_MIN), (U_MAX - 1.5, V_MIN)), ((U_MAX, V_MIN + 1.5), (U_MAX, NOTCH_V0 - 1.5)), ((U_MAX - 1.5, NOTCH_V0), (NOTCH_U + 1.0, NOTCH_V0)),
                 ((NOTCH_U, NOTCH_V0 + 1.0), (NOTCH_U, NOTCH_V1 - 1.0)), ((NOTCH_U + 1.0, NOTCH_V1), (U_MAX - 1.5, NOTCH_V1)), ((U_MAX, NOTCH_V1 + 1.5), (U_MAX, V_MAX - 1.5)),
                 ((U_MAX - 1.5, V_MAX), (U_MIN + 1.5, V_MAX)), ((U_MIN, V_MAX - 1.5), (U_MIN, V_MIN + 1.5))):
        line(a, b, 0.35)
    # la Discovery et ses repères
    u0, v0, u1, v1 = DISCO_OUTLINE
    rect(u0, v0, u1, v1, 0.2, dash=True)
    text("DISCOVERY, côté connecteurs Arduino", u0 + 1.5, v1 - 2.0, 1.2, just="left")
    for name, a, b, c, d in DISCO_MARKS:
        rect(a, b, c, d, 0.12, dash=True)
        if (c - a) >= (d - b):
            text(name, (a + c) / 2, b + 1.3 if (d - b) > 4 else (b + d) / 2, 0.75)
        else:
            text(name, a + 1.4, (b + d) / 2, 0.75, 90)
    # barrettes Arduino : un cercle par broche, son nom à l'extérieur de la carte
    for ref, names in PIN_NAMES.items():
        fp = fps[ref]
        top = pad_uv(fp, 1)[1] < 10
        for i, name in enumerate(names):
            u, v = pad_uv(fp, i + 1)
            circle(u, v, 0.55)
            if i == 0:
                rect(u - 0.9, v - 0.9, u + 0.9, v + 0.9, 0.12)
            text(name, u, V_MIN - 1.0 if top else V_MAX + 1.0, 0.7, 90, "left" if top else "right")
        a, b = pad_uv(fp, 1), pad_uv(fp, len(names))
        text({"J6": "CN5", "J7": "CN6", "J8": "CN8", "J9": "CN9"}[ref], (a[0] + b[0]) / 2, a[1] + (2.4 if top else 2.3), 1.0)
    # borniers et nappe
    for ref, (a, b, c, d) in BODIES.items():
        u, v = pad_uv(fps[ref], 1)
        rect(u + a, v + b, u + c, v + d)
        for n in (1, 2):
            circle(*pad_uv(fps[ref], n), 0.65)
        text(TB_NAMES[ref], u + (a + c) / 2, v + b + 1.4, 0.8)
        text("+", u, v + 2.6, 1.0)
        line((u + a, v + d), (u + c, v + d), 0.4)                 # face d'entrée des fils
    u, v = pad_uv(fps["J5"], 1)
    rect(u - 5.72, v - 20.34, u + 3.18, v + 5.10)                 # corps de l'embase HE10 droite
    for n in range(1, 15):
        circle(*pad_uv(fps["J5"], n), 0.5)
    text("J5 NAPPE ESP32", u - 7.6, v - 7.6, 0.9, 90)
    text("1", u + 1.6, v, 0.9)
    # échelle et titre
    sy = DISCO_OUTLINE[3] + 5.0
    line((0, sy), (50, sy), 0.2)
    for k in range(0, 51, 10):
        line((k, sy - 1.5), (k, sy + 1.5), 0.2)
    text("50 mm : à contrôler à la règle avant de présenter le gabarit", 25, sy + 3.2, 1.2)
    text("GABARIT À L'ÉCHELLE 1 : shield (trait plein) posé sur les connecteurs Arduino de la Discovery (pointillés)",
         DISCO_OUTLINE[0], DISCO_OUTLINE[1] - 4.6, 1.3, just="left")
    text("Les repères en pointillés sont approchés : ce sont eux qu'il faut comparer à la carte.",
         DISCO_OUTLINE[0], DISCO_OUTLINE[1] - 2.2, 1.1, just="left")


def load_fp(libname, fpname):
    lib, name = fpname.split(":")
    fp = pcbnew.FootprintLoad(FPDIR + lib + ".pretty", name)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


def pad_uv(fp, num):
    for p in fp.Pads():
        if p.GetNumber() == str(num):
            return (round(pcbnew.ToMM(p.GetPosition().x) - X0, 3), round(pcbnew.ToMM(p.GetPosition().y) - Y0, 3))
    raise KeyError(num)


def build(d, with_power=True):
    nets, comps = netlist.read(os.path.join(d, "build", NAME + ".net"))
    board = pcbnew.BOARD()
    # réseaux
    netinfo = {}
    for name in sorted(nets):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netinfo[name] = ni
    pad_net = {(r, p): n for n, nodes in nets.items() for r, p in nodes}

    fps = {}
    for ref, c in sorted(comps.items()):
        fp = load_fp(*("", c["footprint"]))
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        if c["tstamp"]:
            fp.SetPath(pcbnew.KIID_PATH("/" + c["tstamp"]))
        board.Add(fp)
        fps[ref] = fp
        for p in fp.Pads():
            n = pad_net.get((ref, p.GetNumber()))
            if n:
                p.SetNet(netinfo[n])

    # barrettes Arduino : sous la carte, orientation trouvée par essai sur les positions imposées
    for ref, (p1, pn) in HEADERS.items():
        fp = fps[ref]
        n = len(fp.Pads())
        ok = False
        fp.SetPosition(P(*p1))
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        for ang in (0, 90, 180, 270):
            fp.SetOrientationDegrees(ang)
            a, b = pad_uv(fp, 1), pad_uv(fp, n)
            if abs(a[0] - p1[0]) < 0.01 and abs(a[1] - p1[1]) < 0.01 and abs(b[0] - pn[0]) < 0.01 and abs(b[1] - pn[1]) < 0.01:
                ok = True
                break
        assert ok, ("barrette", ref, pad_uv(fp, 1), pad_uv(fp, n))
        assert fp.GetLayer() == pcbnew.B_Cu

    for ref, (u, v, ang) in PLACE.items():
        fp = fps[ref]
        fp.SetPosition(P(u, v))
        fp.SetOrientationDegrees(ang)
    for (ref, num), (eu, ev) in EXPECT_PADS.items():
        got = pad_uv(fps[ref], num)
        assert abs(got[0] - eu) < 0.02 and abs(got[1] - ev) < 0.02, ("pastille", ref, num, got, (eu, ev))
    missing = [r for r in fps if r not in PLACE and r not in HEADERS]
    assert not missing, missing

    # textes des empreintes : repère petit, valeur sur la couche de fabrication
    for ref, fp in fps.items():
        r = fp.Reference()
        r.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        r.SetTextThickness(mm(0.13))
        if ref in REFPOS:
            u, v, ang = REFPOS[ref]
            r.SetPosition(P(u, v))
            r.SetTextAngleDegrees(ang)
            r.SetKeepUpright(True)
        fp.Value().SetLayer(pcbnew.F_Fab if fp.GetLayer() == pcbnew.F_Cu else pcbnew.B_Fab)

    # contour
    def seg(a, b):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    def arc(a, m, b):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_ARC)
        s.SetArcGeometry(P(*a), P(*m), P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    r = R_CORNER
    k = r * (1 - 0.70710678)
    # sommets, dans le sens horaire à partir du coin haut gauche ; True = coin sortant arrondi, False = coin rentrant arrondi
    pts = [(U_MIN, V_MIN), (U_MAX, V_MIN), (U_MAX, NOTCH_V0), (NOTCH_U, NOTCH_V0), (NOTCH_U, NOTCH_V1), (U_MAX, NOTCH_V1), (U_MAX, V_MAX), (U_MIN, V_MAX)]
    n = len(pts)
    ends = []
    for i in range(n):
        a, b, c = pts[i - 1], pts[i], pts[(i + 1) % n]
        din = ((b[0] - a[0]), (b[1] - a[1])); l = (din[0] ** 2 + din[1] ** 2) ** 0.5; din = (din[0] / l, din[1] / l)
        dout = ((c[0] - b[0]), (c[1] - b[1])); l = (dout[0] ** 2 + dout[1] ** 2) ** 0.5; dout = (dout[0] / l, dout[1] / l)
        rr = min(r, 1.0) if (din[0] * dout[1] - din[1] * dout[0]) < 0 else r    # coin rentrant : rayon de fraise
        p_in = (b[0] - din[0] * rr, b[1] - din[1] * rr)
        p_out = (b[0] + dout[0] * rr, b[1] + dout[1] * rr)
        kk = rr * (1 - 0.70710678)
        mid = (b[0] - din[0] * kk + dout[0] * kk, b[1] - din[1] * kk + dout[1] * kk)
        arc(p_in, mid, p_out)
        ends.append((p_in, p_out))
    for i in range(n):
        seg(ends[i][1], ends[(i + 1) % n][0])

    # pistes de puissance
    if with_power:
        for net, w, path in power_tracks():
            for a, b in zip(path, path[1:]):
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(mm(w)); t.SetLayer(pcbnew.F_Cu); t.SetNet(netinfo[net])
                t.SetLocked(True)
                board.Add(t)

    # sérigraphie du dessous : affectation de chaque broche de J5 sur l'Audio Kit, à côté de la broche
    def bottom_text(txt, u, v, size=0.9):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(txt); t.SetPosition(P(u, v)); t.SetLayer(pcbnew.B_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(0.15)); t.SetMirrored(True)
        board.Add(t)
    for num, name in J5_NAMES.items():
        u, v = pad_uv(fps["J5"], num)
        w = 0.82 * 0.9 * len(name)
        bottom_text(name, u + (1.5 + w / 2 if num % 2 else -(1.5 + w / 2)), v)
    bottom_text("ESP32-AUDIO-KIT 2x7", -10.8, 5.6, 0.9)
    bottom_text("1", -9.52, 25.5, 0.9)
    # et sur le dessus, de part et d'autre du corps de l'embase droite
    for num, name in J5_NAMES.items():
        u, v = pad_uv(fps["J5"], num)
        w = 0.82 * 0.85 * len(name)
        t = pcbnew.PCB_TEXT(board)
        t.SetText(name); t.SetLayer(pcbnew.F_SilkS)
        # à droite, le texte laisse la place du triangle de la broche 1 dessiné par l'empreinte ; à gauche, les
        # noms de quatre lettres doivent tenir entre l'embase et le bord de la carte
        t.SetPosition(P(u + 3.18 + 2.0 + w / 2, v) if num % 2 else P(u - 3.18 - 0.5 - w / 2, v))
        t.SetTextSize(pcbnew.VECTOR2I(mm(0.85), mm(0.85))); t.SetTextThickness(mm(0.15))
        board.Add(t)
    # sérigraphie du dessus
    for txt, u, v, size in SILK:
        t = pcbnew.PCB_TEXT(board)
        t.SetText(txt); t.SetPosition(P(u, v)); t.SetLayer(pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(max(0.15, size * 0.15)))
        board.Add(t)

    add_template(board, fps)
    return board, fps, netinfo


PRO = {
    "board": {"design_settings": {"rules": {
        "min_clearance": 0.2, "min_track_width": 0.25, "min_via_diameter": 0.6, "min_through_hole_diameter": 0.3,
        "min_via_annular_width": 0.13, "min_copper_edge_clearance": 0.4, "min_hole_clearance": 0.25, "min_hole_to_hole": 0.5,
        "min_silk_clearance": 0.0, "min_text_height": 0.7, "min_text_thickness": 0.1, "solder_mask_to_copper_clearance": 0.0},
        "track_widths": [0.0, 0.3, 0.6, 1.0, 1.5, 2.0], "via_dimensions": [{"diameter": 0.0, "drill": 0.0}, {"diameter": 0.8, "drill": 0.4}]}},
    "meta": {"filename": NAME + ".kicad_pro", "version": 3},
    "net_settings": {
        "classes": [
            {"name": "Default", "clearance": 0.25, "track_width": 0.3, "via_diameter": 0.8, "via_drill": 0.4, "priority": 2147483647,
             "bus_width": 12, "wire_width": 6, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "line_style": 0,
             "microvia_diameter": 0.3, "microvia_drill": 0.1, "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "tuning_profile": ""},
            {"name": "Puissance", "clearance": 0.3, "track_width": 1.0, "via_diameter": 1.0, "via_drill": 0.5, "priority": 0,
             "bus_width": 12, "wire_width": 6, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "line_style": 0,
             "microvia_diameter": 0.3, "microvia_drill": 0.1, "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "tuning_profile": ""},
            {"name": "Masse", "clearance": 0.25, "track_width": 0.6, "via_diameter": 0.8, "via_drill": 0.4, "priority": 1,
             "bus_width": 12, "wire_width": 6, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "line_style": 0,
             "microvia_diameter": 0.3, "microvia_drill": 0.1, "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "tuning_profile": ""},
        ],
        "meta": {"version": 5}, "net_colors": None, "netclass_assignments": None,
        "netclass_patterns": [{"netclass": "Puissance", "pattern": p} for p in ("+12V", "/+12V_AMP", "+5V", "/+3V3_ESP", "/VREG_IN")]
                             + [{"netclass": "Masse", "pattern": "GND"}],
    },
    "schematic": {"meta": {"version": 1}}, "sheets": [], "text_variables": {},
}


if __name__ == "__main__":
    d = sys.argv[1]
    board, fps, netinfo = build(d, "--no-power" not in sys.argv)
    json.dump(PRO, open(os.path.join(d, NAME + ".kicad_pro"), "w"), indent=2)
    out = os.path.join(d, NAME + ".kicad_pcb")
    pcbnew.SaveBoard(out, board)
    print("écrit :", out, "|", len(fps), "empreintes,", len(netinfo), "réseaux")
    for ref in ("J6", "J7", "J8", "J9", "J5", "J1", "J3"):
        fp = fps[ref]
        n = len(fp.Pads())
        print("  ", ref, "broche 1", pad_uv(fp, 1), "broche", n, pad_uv(fp, n), "face", "dessous" if fp.GetLayer() == pcbnew.B_Cu else "dessus")
