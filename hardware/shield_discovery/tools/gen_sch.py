#!/usr/bin/env python3
"""Schéma KiCad du shield de la Discovery (radio-réveil Tuner 1975).

  python3 gen_sch.py <dossier du projet>

Écrit shield_discovery.kicad_sch. Les connexions voulues sont décrites deux fois : par le dessin
(fils et étiquettes) et par la table EXPECTED, que verify_sch.py compare à la netlist extraite
par KiCad.
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from schlib import Sch

NAME = "shield_discovery"

FP = dict(
    R="Resistor_SMD:R_0805_2012Metric", R1206="Resistor_SMD:R_1206_3216Metric",
    C="Capacitor_SMD:C_0805_2012Metric", C1206="Capacitor_SMD:C_1206_3216Metric",
    CP="Capacitor_SMD:CP_Elec_6.3x7.7",
    SMB="Diode_SMD:D_SMB", SMA="Diode_SMD:D_SMA", LED="LED_SMD:LED_0805_2012Metric",
    SO8="Package_SO:SOIC-8_3.9x4.9mm_P1.27mm", SOT23="Package_TO_SOT_SMD:SOT-23", SOT223="Package_TO_SOT_SMD:SOT-223-3_TabPin2",
    TB508="TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal",
    IDC="Connector_IDC:IDC-Header_2x07_P2.54mm_Vertical",
    H10="Connector_PinHeader_2.54mm:PinHeader_1x10_P2.54mm_Vertical",
    H08="Connector_PinHeader_2.54mm:PinHeader_1x08_P2.54mm_Vertical",
    H06="Connector_PinHeader_2.54mm:PinHeader_1x06_P2.54mm_Vertical",
    TP="TestPoint:TestPoint_THTPad_D2.0mm_Drill1.0mm",
)

# Connexions attendues : {réseau: [(repère, broche), ...]}. Les noms sont ceux de la netlist de KiCad.
EXPECTED = {
    "+12V": [("J1", 1), ("J2", 1), ("D1", 1), ("C1", 1), ("R1", 1), ("C2", 1), ("Q1", 1), ("Q1", 2), ("Q1", 3), ("TP1", 1)],
    "/+12V_AMP": [("Q1", 5), ("Q1", 6), ("Q1", 7), ("Q1", 8), ("C3", 1), ("R5", 1), ("J4", 1), ("TP2", 1)],
    "/Q1_G": [("Q1", 4), ("R1", 2), ("C2", 2), ("C3", 2), ("R2", 1)],
    "/Q2_D": [("R2", 2), ("Q2", 3)],
    "/Q2_G": [("Q2", 1), ("R3", 2), ("R4", 1)],
    "/LED_A": [("R5", 2), ("LED1", 2)],
    "/AMP_EN": [("R3", 1), ("J6", 1)],
    "+5V": [("J3", 1), ("D2", 1), ("C4", 1), ("D3", 2), ("TP3", 1), ("J8", 5)],
    "/VREG_IN": [("D3", 1), ("C5", 1), ("U1", 3)],
    "/+3V3_ESP": [("U1", 2), ("C6", 1), ("C7", 1), ("TP4", 1), ("J5", 1), ("J5", 3)],
    "GND": [("J1", 2), ("J2", 2), ("J4", 2), ("J3", 2), ("D1", 2), ("C1", 2), ("Q2", 2), ("R4", 2), ("LED1", 1),
            ("D2", 2), ("C4", 2), ("C5", 2), ("U1", 1), ("C6", 2), ("C7", 2), ("TP5", 1),
            ("J5", 2), ("J5", 13), ("J6", 7), ("J8", 6), ("J8", 7)],
    "/D13_SCK": [("J6", 6), ("R10", 2)], "/ESP_SCK": [("R10", 1), ("J5", 6)],
    "/D11_MOSI": [("J6", 4), ("R11", 2)], "/ESP_MOSI": [("R11", 1), ("J5", 8)],
    "/D12_MISO": [("J6", 5), ("R12", 2)], "/ESP_MISO": [("R12", 1), ("J5", 12)],
    "/D10_CS": [("J6", 3), ("R13", 2)], "/ESP_CS": [("R13", 1), ("J5", 4)],
    "/D3_RDY": [("J7", 4), ("R14", 2)], "/ESP_RDY": [("R14", 1), ("J5", 10)],
    "/D7_RST": [("J7", 8), ("R15", 2)], "/ESP_RST": [("R15", 1), ("J5", 9)],
    "/D1_TX": [("J7", 2), ("R16", 2)], "/ESP_RX0": [("R16", 1), ("J5", 5)],
    "/D0_RX": [("J7", 1), ("R17", 2)], "/ESP_TX0": [("R17", 1), ("J5", 7)],
    "/D2_BOOT": [("J7", 3), ("R18", 2)], "/ESP_IO0": [("R18", 1), ("J5", 11)],
}
# Broches laissées volontairement en l'air
UNCONNECTED = [("J5", 14), ("J6", 2), ("J6", 8), ("J6", 9), ("J6", 10), ("J7", 5), ("J7", 6), ("J7", 7),
               ("J8", 1), ("J8", 2), ("J8", 3), ("J8", 4), ("J8", 8)] + [("J9", i) for i in range(1, 7)]


def build(date=""):
    s = Sch("Shield Discovery : alimentations, ampli et liaison ESP32", paper="A3", project=NAME, rev="1.0", date=date,
            company="Radio-réveil Tuner 1975")
    G = 2.54

    def gnd(x, y, rot=0):
        s.power("GND", x, y, rot)

    def res_v(ref, x, yc, value, fp=FP["R"], **kw):
        """Résistance verticale : broche 1 en haut."""
        return s.place(ref, "Device", "R", x, yc, 0, value=value, footprint=fp, ref_at=(x + 2.54, yc - 1.27, 0, "left"),
                       val_at=(x + 2.54, yc + 1.27, 0, "left"), **kw)

    def res_h(ref, xc, y, value, fp=FP["R"], **kw):
        """Résistance horizontale : broche 1 à gauche."""
        return s.place(ref, "Device", "R", xc, y, 90, value=value, footprint=fp, ref_at=(xc - 3.3, y - 2.54, 0),
                       val_at=(xc + 3.3, y - 2.54, 0), **kw)

    def cap_v(ref, x, yc, value, pol=False, fp=None):
        return s.place(ref, "Device", "C_Polarized" if pol else "C", x, yc, 0, value=value, footprint=fp or (FP["CP"] if pol else FP["C"]),
                       ref_at=(x + 3.2, yc - 1.27, 0, "left"), val_at=(x + 3.2, yc + 1.27, 0, "left"))

    def diode_v(ref, sym, x, yc, value, fp, lib="Device"):
        """Diode verticale, cathode (broche 1) en haut."""
        return s.place(ref, lib, sym, x, yc, 270, value=value, footprint=fp, ref_at=(x + 3.2, yc - 1.27, 0, "left"), val_at=(x + 3.2, yc + 1.27, 0, "left"))

    def term(ref, x, y, value, fp, mirror="y"):
        if mirror:
            ra, va = (x - 2.54, y - 5.08, 0, "right"), (x - 2.54, y + 6.35, 0, "right")
        else:
            ra, va = (x + 2.54, y - 5.08, 0, "left"), (x + 5.08, y + 6.35, 0, "right")
        return s.place(ref, "Connector", "Screw_Terminal_01x02", x, y, 0, mirror, value=value, footprint=fp, ref_at=ra, val_at=va)

    def tp(ref, x, y, value):
        return s.place(ref, "Connector", "TestPoint", x, y, 0, value=value, footprint=FP["TP"], in_bom=False,
                       ref_at=(x + 1.6, y - 4.6, 0, "left"), val_at=(x + 1.6, y - 2.4, 0, "left"))

    def lab_left(name, x, y, stub=5.08):
        """Étiquette à gauche d'une broche, au bout d'un petit fil."""
        s.wire((x, y), (x - stub, y))
        s.label(name, x - stub, y, 180, "right bottom")

    def lab_right(name, x, y, stub=5.08):
        s.wire((x, y), (x + stub, y))
        s.label(name, x + stub, y, 0, "left bottom")

    # ---------------------------------------------------------------- A. 12 V et interrupteur de l'ampli
    s.text("12 V : entrée, départ du convertisseur 5 V, interrupteur de l'ampli (D8)", 22.86, 27.94, 2.2, True)
    s.box(20.32, 30.48, 208.28, 106.68)
    YR = 45.72
    term("J1", 30.48, YR, "12V IN (IRM-30)", FP["TB508"])
    s.wire(s.pin("J1", 2), (40.64, 48.26), (40.64, 50.8))
    gnd(40.64, 50.8)
    # rail +12V : J1 … source de Q1
    xs = [35.56, 43.18, 50.8, 68.58, 81.28, 91.44, 101.6, 111.76, 121.92]
    for a, b in zip(xs, xs[1:]):
        s.wire((a, YR), (b, YR))
    s.power("PWR_FLAG", 43.18, YR)
    diode_v("D1", "D_Zener", 50.8, 53.34, "SMBJ15A", FP["SMB"])
    s.wire((50.8, YR), s.pin("D1", 1)); s.wire(s.pin("D1", 2), (50.8, 59.69)); gnd(50.8, 59.69)
    cap_v("C1", 68.58, 53.34, "100µF 25V", pol=True)
    s.wire((68.58, YR), s.pin("C1", 1)); s.wire(s.pin("C1", 2), (68.58, 59.69)); gnd(68.58, 59.69)
    tp("TP1", 81.28, YR, "+12V")
    s.power("+12V", 91.44, YR)
    # J2 : départ vers le convertisseur
    term("J2", 30.48, 76.2, "12V vers convertisseur 5V", FP["TB508"])
    s.wire(s.pin("J2", 1), (43.18, 76.2), (43.18, 73.66)); s.power("+12V", 43.18, 73.66)
    s.wire(s.pin("J2", 2), (40.64, 78.74), (40.64, 81.28)); gnd(40.64, 81.28)
    # Q1 et son réseau de grille
    YG = 66.04
    res_v("R1", 101.6, 57.15, "220k")
    s.wire((101.6, YR), s.pin("R1", 1)); s.wire(s.pin("R1", 2), (101.6, YG))
    cap_v("C2", 111.76, 57.15, "2.2µF 25V")
    s.wire((111.76, YR), s.pin("C2", 1)); s.wire(s.pin("C2", 2), (111.76, YG))
    s.place("Q1", "Transistor_FET", "IRF7404", 127.0, 48.26, 90, "y", value="AO4407A", footprint=FP["SO8"],
            ref_at=(127.0, 36.83, 0), val_at=(127.0, 39.37, 0))
    assert s.pin("Q1", 1) == (121.92, YR) and s.pin("Q1", 5) == (132.08, YR) and s.pin("Q1", 4) == (127.0, 53.34), s.parts["Q1"]["pins"]
    s.wire((101.6, YG), (111.76, YG)); s.wire((111.76, YG), (127.0, YG)); s.wire((127.0, YG), (142.24, YG))
    s.wire(s.pin("Q1", 4), (127.0, YG))
    s.label("Q1_G", 116.84, YG, 0, "left bottom")
    s.wire((116.84, YG), (116.84, YG))
    cap_v("C3", 142.24, 57.15, "100nF 50V")
    s.wire(s.pin("C3", 2), (142.24, YG))
    # rail +12V_AMP : drain de Q1 … J4
    xo = [132.08, 142.24, 152.4, 165.1, 175.26, 187.96]
    for a, b in zip(xo, xo[1:]):
        s.wire((a, YR), (b, YR))
    s.wire((142.24, YR), s.pin("C3", 1))
    s.label("+12V_AMP", 152.4, YR, 0, "left bottom")
    res_v("R5", 165.1, 53.34, "2.2k", FP["R1206"])
    s.wire((165.1, YR), s.pin("R5", 1))
    s.place("LED1", "Device", "LED", 165.1, 64.77, 90, value="LED rouge", footprint=FP["LED"], ref_at=(171.45, 63.5, 0), val_at=(174.0, 66.04, 0))
    s.wire(s.pin("R5", 2), s.pin("LED1", 2)); s.label("LED_A", 165.1, 59.69, 180, "right bottom")
    s.wire(s.pin("LED1", 1), (165.1, 71.12)); gnd(165.1, 71.12)
    tp("TP2", 175.26, YR, "+12V_AMP")
    term("J4", 193.04, YR, "12V AMP (TPA3118)", FP["TB508"], mirror=None)
    assert s.pin("J4", 1) == (187.96, YR)
    s.wire(s.pin("J4", 2), (182.88, 48.26), (182.88, 50.8)); gnd(182.88, 50.8)
    # commande
    res_v("R2", 127.0, 73.66, "220k")
    s.wire((127.0, YG), s.pin("R2", 1))
    s.place("Q2", "Transistor_FET", "2N7002", 124.46, 85.09, 0, value="2N7002", footprint=FP["SOT23"], ref_at=(130.81, 83.82, 0, "left"), val_at=(130.81, 86.36, 0, "left"))
    assert s.pin("Q2", 3) == (127.0, 80.01) and s.pin("Q2", 2) == (127.0, 90.17) and s.pin("Q2", 1) == (119.38, 85.09)
    s.wire(s.pin("R2", 2), s.pin("Q2", 3)); s.label("Q2_D", 127.0, 78.74, 0, "left bottom")
    s.wire(s.pin("Q2", 2), (127.0, 92.71)); gnd(127.0, 92.71)
    res_v("R4", 114.3, 91.44, "100k")
    s.wire((114.3, 85.09), s.pin("R4", 1)); s.wire(s.pin("R4", 2), (114.3, 97.79)); gnd(114.3, 97.79)
    res_h("R3", 104.14, 85.09, "1k")
    s.wire(s.pin("R3", 2), (114.3, 85.09)); s.wire((114.3, 85.09), s.pin("Q2", 1))
    s.label("Q2_G", 109.22, 85.09, 0, "left bottom")
    lab_left("AMP_EN", *s.pin("R3", 1))
    s.text("AMP_EN = D8 (PJ5). R4 tient l'ampli éteint tant que D8 n'est pas pilotée.", 22.86, 95.25, 1.4)
    s.text("C3 fixe la montée de la sortie : 0,35 A d'appel pour 1000 µF.", 22.86, 99.06, 1.4)
    s.text("C2 bloque Q1 au branchement du secteur.", 22.86, 102.87, 1.4)

    # ---------------------------------------------------------------- B. 5 V et 3,3 V
    s.text("5 V : retour du convertisseur, Discovery (CN8-5, JP6 sur U5V), régulateur 3,3 V de l'ESP32", 22.86, 121.92, 2.2, True)
    s.box(20.32, 124.46, 208.28, 165.1)
    Y5 = 139.7
    term("J3", 30.48, Y5, "5V du convertisseur", FP["TB508"])
    s.wire(s.pin("J3", 2), (40.64, 142.24), (40.64, 147.32)); gnd(40.64, 147.32)
    x5 = [35.56, 43.18, 50.8, 68.58, 81.28, 91.44, 102.87]
    for a, b in zip(x5, x5[1:]):
        s.wire((a, Y5), (b, Y5))
    s.power("PWR_FLAG", 43.18, Y5)
    diode_v("D2", "D_Zener", 50.8, 147.32, "SMBJ5.0A", FP["SMB"])
    s.wire((50.8, Y5), s.pin("D2", 1)); s.wire(s.pin("D2", 2), (50.8, 153.67)); gnd(50.8, 153.67)
    cap_v("C4", 68.58, 147.32, "220µF 16V", pol=True)
    s.wire((68.58, Y5), s.pin("C4", 1)); s.wire(s.pin("C4", 2), (68.58, 153.67)); gnd(68.58, 153.67)
    tp("TP3", 81.28, Y5, "+5V")
    s.power("+5V", 91.44, Y5)
    s.place("D3", "Diode", "SS14", 106.68, Y5, 180, value="SS14", footprint=FP["SMA"], ref_at=(106.68, 134.62, 0), val_at=(106.68, 137.16, 0))
    assert s.pin("D3", 2) == (102.87, Y5) and s.pin("D3", 1) == (110.49, Y5)
    xv = [110.49, 116.84, 120.65, 124.46]
    for a, b in zip(xv, xv[1:]):
        s.wire((a, Y5), (b, Y5))
    cap_v("C5", 116.84, 147.32, "10µF 25V")
    s.wire((116.84, Y5), s.pin("C5", 1)); s.wire(s.pin("C5", 2), (116.84, 153.67)); gnd(116.84, 153.67)
    s.power("PWR_FLAG", 120.65, Y5)
    s.label("VREG_IN", 111.76, Y5, 0, "left bottom")
    s.place("U1", "Regulator_Linear", "LD1117S33TR_SOT223", 132.08, Y5, 0, value="LDL1117S33R", footprint=FP["SOT223"],
            ref_at=(132.08, 129.54, 0), val_at=(132.08, 132.08, 0))
    assert s.pin("U1", 3) == (124.46, Y5) and s.pin("U1", 2) == (139.7, Y5) and s.pin("U1", 1) == (132.08, 147.32)
    s.wire(s.pin("U1", 1), (132.08, 149.86)); gnd(132.08, 149.86)
    x3 = [139.7, 147.32, 160.02, 170.18, 180.34]
    for a, b in zip(x3, x3[1:]):
        s.wire((a, Y5), (b, Y5))
    cap_v("C6", 147.32, 147.32, "22µF 10V", fp=FP["C1206"])
    s.wire((147.32, Y5), s.pin("C6", 1)); s.wire(s.pin("C6", 2), (147.32, 153.67)); gnd(147.32, 153.67)
    cap_v("C7", 160.02, 147.32, "100µF 25V", pol=True)
    s.wire((160.02, Y5), s.pin("C7", 1)); s.wire(s.pin("C7", 2), (160.02, 153.67)); gnd(160.02, 153.67)
    tp("TP4", 170.18, Y5, "+3V3_ESP")
    s.label("+3V3_ESP", 180.34, Y5, 0, "left bottom")
    tp("TP5", 187.96, 152.4, "GND")
    s.wire((187.96, 152.4), (198.12, 152.4)); s.power("PWR_FLAG", 198.12, 152.4)
    gnd(187.96, 152.4)
    s.text("U1 : brochage GND / OUT / IN (LDL1117S33R, AP2114H-3.3). Un AP7361C a un autre brochage.", 22.86, 161.93, 1.4)
    s.text("D3 empêche le 3,3 V de l'Audio Kit (branché sur son USB) de remonter vers le 5 V du poste.", 22.86, 164.47, 1.4)

    # ---------------------------------------------------------------- C. Nappe ESP32 et résistances série
    s.text("Nappe ESP32 (J5), résistances série", 218.44, 27.94, 2.2, True)
    s.box(215.9, 30.48, 304.8, 165.1)
    series = [("R10", "100", "ESP_SCK", "D13_SCK"), ("R11", "100", "ESP_MOSI", "D11_MOSI"), ("R12", "100", "ESP_MISO", "D12_MISO"),
              ("R13", "100", "ESP_CS", "D10_CS"), ("R14", "100", "ESP_RDY", "D3_RDY"), ("R15", "100", "ESP_RST", "D7_RST"),
              ("R16", "1k", "ESP_RX0", "D1_TX"), ("R17", "470", "ESP_TX0", "D0_RX"), ("R18", "1k", "ESP_IO0", "D2_BOOT")]
    for i, (ref, val, left, right) in enumerate(series):
        y = 43.18 + 7.62 * i + (5.08 if i >= 6 else 0)
        res_h(ref, 259.08, y, val)
        lab_left(left, *s.pin(ref, 1))
        lab_right(right, *s.pin(ref, 2))
    s.text("Liaison série de secours (option) :", 238.76, 87.63, 1.4)
    s.text("résistance non montée = ligne isolée", 238.76, 111.76, 1.4)
    # J5
    s.place("J5", "Connector_Generic", "Conn_02x07_Odd_Even", 256.54, 137.16, 0, value="ESP32 Audio Kit (2x7)", footprint=FP["IDC"],
            ref_at=(246.38, 124.46, 0), val_at=(246.38, 121.92, 0))
    # Numérotation des embases HE10 : broches impaires sur une rangée, paires sur l'autre, la 2 en face de la 1.
    # Sur l'Audio Kit, la broche 1 est le 3V3 du coin de la carte : rangée du bord = impaires, rangée intérieure =
    # paires. Toute autre affectation des rangées donne l'image miroir de la barrette, que la nappe ne rattrape pas.
    j5 = {1: "+3V3_ESP", 2: "GND", 3: "+3V3_ESP", 4: "ESP_CS", 5: "ESP_RX0", 6: "ESP_SCK", 7: "ESP_TX0", 8: "ESP_MOSI",
          9: "ESP_RST", 10: "ESP_RDY", 11: "ESP_IO0", 12: "ESP_MISO", 13: "GND", 14: None}
    for n, net in j5.items():
        x, y = s.pin("J5", n)
        left = n % 2 == 1
        if net is None:
            s.nc(x, y)
        elif net == "GND":
            if not left:  # broche 2, en haut à droite : la masse part vers le haut
                s.wire((x, y), (x + 2.54, y), (x + 2.54, y - 5.08)); gnd(x + 2.54, y - 5.08, 180)
            else:         # broche 13, en bas à gauche
                s.wire((x, y), (x - 2.54, y), (x - 2.54, y + 5.08)); gnd(x - 2.54, y + 5.08)
        elif left:
            lab_left(net, x, y)
        else:
            lab_right(net, x, y)
    s.text("Brochage relevé sur la barrette de l'Audio Kit :", 223.52, 157.48, 1.4)
    s.text("1 3V3 (coin de la carte), 3 3V3, 5 RX0, 7 TX0, 9 RST, 11 IO0, 13 GND", 223.52, 160.02, 1.4)
    s.text("2 GND, 4 IO5, 6 IO18, 8 IO23, 10 IO19, 12 IO22, 14 IO21 (non relié)", 223.52, 162.56, 1.4)
    # ---------------------------------------------------------------- D. Connecteurs Arduino de la Discovery
    s.text("Connecteurs Arduino de la Discovery", 314.96, 27.94, 2.2, True)
    s.box(312.42, 30.48, 398.78, 165.1)

    def header(ref, sym, x, y, value, fp, nets, notes):
        P = s.place(ref, "Connector_Generic", sym, x, y, 0, value=value, footprint=fp, ref_at=(x, y - 15.5 if sym.endswith("10") else y - 12.9 if sym.endswith("08") else y - 10.4, 0),
                    val_at=(x + 1.27, y + (17.0 if sym.endswith("10") else 14.5 if sym.endswith("08") else 12.0), 0))
        for n in sorted(P, key=int):
            px, py = P[n]
            net = nets.get(int(n))
            if net is None:
                s.nc(px, py)
            elif net == "GND":
                s.wire((px, py), (px - 5.08, py))
                if nets.get(int(n) + 1) == "GND":
                    s.wire((px - 5.08, py), (px - 5.08, py + 2.54))
                else:
                    s.wire((px - 5.08, py), (px - 5.08, py + 3.81)); gnd(px - 5.08, py + 3.81)
            elif net == "+5V":
                s.wire((px, py), (px - 15.24, py), (px - 15.24, py - 2.54)); s.power("+5V", px - 15.24, py - 2.54)
            else:
                lab_left(net, px, py)
            s.text(notes[int(n) - 1], x + 5.08, py + 0.6, 1.2)

    header("J6", "Conn_01x10", 345.44, 50.8, "CN5", FP["H10"],
           {1: "AMP_EN", 3: "D10_CS", 4: "D11_MOSI", 5: "D12_MISO", 6: "D13_SCK", 7: "GND"},
           ["D8 · PJ5 · commande ampli", "D9 · PJ6", "D10 · PK1 · CS", "D11 · PJ10 · SPI5_MOSI", "D12 · PJ11 · SPI5_MISO",
            "D13 · PK0 · SPI5_SCK", "GND", "AVDD", "D14 · I2C4_SDA", "D15 · I2C4_SCL"])
    header("J7", "Conn_01x08", 345.44, 86.36, "CN6", FP["H08"],
           {1: "D0_RX", 2: "D1_TX", 3: "D2_BOOT", 4: "D3_RDY", 8: "D7_RST"},
           ["D0 · PJ9 · UART8_RX", "D1 · PJ8 · UART8_TX", "D2 · PJ3 · IO0 de l'ESP32", "D3 · PF8 · PRÊT (TIM13_CH1)",
            "D4 · PJ4", "D5 · PA6", "D6 · PJ7", "D7 · PJ0 · RST de l'ESP32"])
    header("J8", "Conn_01x08", 345.44, 119.38, "CN8", FP["H08"],
           {5: "+5V", 6: "GND", 7: "GND"},
           ["NC (E5V par 1 k)", "IOREF", "NRST", "3V3 (non utilisé)", "+5V : alimente la Discovery", "GND", "GND", "VIN (6 à 9 V : non utilisé)"])
    header("J9", "Conn_01x06", 345.44, 149.86, "CN9", FP["H06"], {},
           ["A0", "A1", "A2", "A3", "A4", "A5"])

    s.text("Radio-réveil Tuner 1975 · shield de la Discovery STM32H747I-DISCO", 22.86, 180.34, 2.6, True)
    s.text("Étude et valeurs : docs/cablage_shield_alimentation.html · schéma généré par hardware/shield_discovery/tools/gen_sch.py", 22.86, 185.42, 1.6)
    s.text("Borniers : quatre fois le même modèle, au pas de 5,08 mm (fils jusqu'à 1,5 mm², AWG 16). J3, le 5 V, est à l'écart des trois autres.", 22.86, 195.58, 1.6)
    s.text("Ne jamais amener le 12 V sur J3 : le rail +5V de la Discovery n'a aucune protection.", 22.86, 190.5, 1.6)
    return s


if __name__ == "__main__":
    out = sys.argv[1]
    date = sys.argv[2] if len(sys.argv) > 2 else ""
    os.makedirs(out, exist_ok=True)
    s = build(date)
    path = os.path.join(out, NAME + ".kicad_sch")
    open(path, "w", encoding="utf-8").write(s.render())
    print("écrit :", path, "| composants :", len([r for r in s.parts if not r.startswith("#")]))
