# -*- coding: utf-8 -*-
"""Maquettes de silhouettes pour le radio-réveil DAB+ (vues de face et de profil à l'échelle).

Chaque concept respecte les pièces réelles : STM32H747I-DISCO (verre 106,7 x 59,7, PCB 127 x 88,
empilement 24 mm, verre affleurant un bord du PCB), Visaton FRS 8 (cadre 78, profondeur 40),
grille emboutie (perçage Ø71, collerette Ø80 supposée), IRM-30-12ST, ESP32-Audio-Kit 82 x 68,
dongle DAB, antenne télescopique SMA (153 mm repliée).

Lancement : python3 maquettes.py  ->  maquette_*.svg/.png et maquettes_comparatif.png
"""
import math
import os
import subprocess

OUT = os.path.dirname(os.path.abspath(__file__))

FR4, SILK, GLASS, BRASS, CHROME = "#1b1f1d", "#e9e5da", "#0a0c10", "#c9a24b", "#c9cdd3"
WOOD, WOOD_D, INK, MUTED = "#b98a5a", "#8d6239", "#1d1d1f", "#6b6b70"
FONT = "Futura, Avenir Next, Helvetica, sans-serif"
DISP = "DIN Condensed, Avenir Next Condensed, Helvetica, sans-serif"

DEFS = """<defs>
<pattern id="wood" patternUnits="userSpaceOnUse" width="90" height="9">
  <rect width="90" height="9" fill="%s"/>
  <path d="M0 3 C 20 1, 40 5, 90 3" stroke="%s" stroke-width="0.8" fill="none" opacity="0.55"/>
  <path d="M0 7 C 30 8, 55 5, 90 7.5" stroke="%s" stroke-width="0.5" fill="none" opacity="0.4"/>
</pattern>
<pattern id="woodv" patternUnits="userSpaceOnUse" width="9" height="90">
  <rect width="9" height="90" fill="%s"/>
  <path d="M3 0 C 1 20, 5 40, 3 90" stroke="%s" stroke-width="0.8" fill="none" opacity="0.55"/>
  <path d="M7 0 C 8 30, 5 55, 7.5 90" stroke="%s" stroke-width="0.5" fill="none" opacity="0.4"/>
</pattern>
<radialGradient id="dome" cx="0.4" cy="0.35" r="0.75">
  <stop offset="0" stop-color="#4a4d52"/><stop offset="1" stop-color="#16181b"/>
</radialGradient>
<linearGradient id="lcd" x1="0" y1="0" x2="0" y2="1">
  <stop offset="0" stop-color="#14202b"/><stop offset="1" stop-color="#0b1117"/>
</linearGradient>
<linearGradient id="chrome" x1="0" y1="0" x2="1" y2="0">
  <stop offset="0" stop-color="#9aa0a8"/><stop offset="0.45" stop-color="#eef1f4"/><stop offset="1" stop-color="#8b9199"/>
</linearGradient>
</defs>""" % (WOOD, WOOD_D, WOOD_D, WOOD, WOOD_D, WOOD_D)


class View:
    """Vue orthogonale : x (mm) vers la droite, z (mm) vers le haut, origine en (ox, oy) pixels."""

    def __init__(self, ox, oy, s):
        self.ox, self.oy, self.s, self.out = ox, oy, s, []

    def X(self, x): return self.ox + x * self.s
    def Y(self, z): return self.oy - z * self.s
    def add(self, t): self.out.append(t)

    def poly(self, pts, fill, stroke=INK, sw=1.2, extra=""):
        d = " ".join("%.1f,%.1f" % (self.X(x), self.Y(z)) for x, z in pts)
        self.add('<polygon points="%s" fill="%s" stroke="%s" stroke-width="%.1f" %s/>' % (d, fill, stroke, sw, extra))

    def rect(self, x, z, w, h, fill, stroke=INK, sw=1.2, r=0, extra=""):
        self.add('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%.1f" fill="%s" stroke="%s" stroke-width="%.1f" %s/>'
                 % (self.X(x), self.Y(z + h), w * self.s, h * self.s, r * self.s, fill, stroke, sw, extra))

    def circle(self, x, z, r, fill, stroke=INK, sw=1.0, extra=""):
        self.add('<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s" stroke="%s" stroke-width="%.1f" %s/>'
                 % (self.X(x), self.Y(z), r * self.s, fill, stroke, sw, extra))

    def path(self, d_mm, fill, stroke=INK, sw=1.2, extra=""):
        """d_mm : liste de commandes ('M', x, z) / ('L', x, z) / ('A', r, large, sweep, x, z) / ('Z',)."""
        parts = []
        for c in d_mm:
            if c[0] in "ML":
                parts.append("%s%.1f,%.1f" % (c[0], self.X(c[1]), self.Y(c[2])))
            elif c[0] == "A":
                parts.append("A%.1f,%.1f 0 %d %d %.1f,%.1f" % (c[1] * self.s, c[1] * self.s, c[2], c[3], self.X(c[4]), self.Y(c[5])))
            elif c[0] == "Q":
                parts.append("Q%.1f,%.1f %.1f,%.1f" % (self.X(c[1]), self.Y(c[2]), self.X(c[3]), self.Y(c[4])))
            else:
                parts.append("Z")
        self.add('<path d="%s" fill="%s" stroke="%s" stroke-width="%.1f" %s/>' % (" ".join(parts), fill, stroke, sw, extra))

    def text(self, x, z, t, size=11, fill=SILK, anchor="middle", font=FONT, weight="normal", ls=0.0, extra=""):
        self.add('<text x="%.1f" y="%.1f" font-family="%s" font-size="%.1f" font-weight="%s" fill="%s" text-anchor="%s" letter-spacing="%.1f" %s>%s</text>'
                 % (self.X(x), self.Y(z), font, size, weight, fill, anchor, ls, extra, t))

    def line(self, x0, z0, x1, z1, stroke=INK, sw=1.0, extra=""):
        self.add('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="%.1f" %s/>'
                 % (self.X(x0), self.Y(z0), self.X(x1), self.Y(z1), stroke, sw, extra))

    # --- cotes -----------------------------------------------------------------------------
    def dimH(self, x0, x1, z, label, off=26):
        y = self.Y(z) + off
        self.add('<g stroke="%s" stroke-width="0.8" fill="none"><line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/>'
                 '<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/><line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/></g>'
                 % (MUTED, self.X(x0), y, self.X(x1), y, self.X(x0), y - 6, self.X(x0), y + 6, self.X(x1), y - 6, self.X(x1), y + 6))
        self.add('<text x="%.1f" y="%.1f" font-family="%s" font-size="12" fill="%s" text-anchor="middle">%s</text>'
                 % ((self.X(x0) + self.X(x1)) / 2, y - 4, FONT, MUTED, label))

    def dimV(self, z0, z1, x, label, off=26):
        xx = self.X(x) + off
        self.add('<g stroke="%s" stroke-width="0.8" fill="none"><line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/>'
                 '<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/><line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f"/></g>'
                 % (MUTED, xx, self.Y(z0), xx, self.Y(z1), xx - 6, self.Y(z0), xx + 6, self.Y(z0), xx - 6, self.Y(z1), xx + 6, self.Y(z1)))
        ym = (self.Y(z0) + self.Y(z1)) / 2
        self.add('<text x="%.1f" y="%.1f" font-family="%s" font-size="12" fill="%s" text-anchor="middle" transform="rotate(-90 %.1f %.1f)">%s</text>'
                 % (xx - 5, ym, FONT, MUTED, xx - 5, ym, label))


# ---------------------------------------------------------------------------------------------
# Éléments de façade (vue de face)
# ---------------------------------------------------------------------------------------------
def screw(v, x, z, r=4):
    v.circle(x, z, r, "url(#chrome)", "#55595f", 0.8)
    v.line(x - r * 0.6, z, x + r * 0.6, z, "#55595f", 1.0)


def screen(v, cx, cz, station="FIP", info="DAB+  ·  11A  ·  128 kb/s"):
    """Verre 106,7 x 59,7 centré (cx, cz), zone active, 4 vis de l'écran (carte retournée)."""
    v.rect(cx - 53.65, cz - 30.15, 107.3, 60.3, "#050608", "#000", 1.4, r=0.6)
    ax0, az0, aw, ah = cx - 43.6, cz - 26.35, 87.2, 52.7
    v.rect(ax0, az0, aw, ah, "url(#lcd)", "none", 0)
    v.text(cx, cz + 3, "07:30", 34 * v.s / 2.4, "#ffb347", font=DISP, weight="bold")
    v.text(cx, cz - 11, station, 12 * v.s / 2.4, "#cfe7ff", font=FONT, weight="bold", ls=2)
    v.text(cx, cz - 19, info, 7 * v.s / 2.4, "#7fa7c9", font=FONT)
    v.line(ax0 + 6, az0 + 5, ax0 + aw - 6, az0 + 5, "#2c4a63", 1.2)
    v.line(ax0 + 6, az0 + 5, ax0 + 6 + aw * 0.42, az0 + 5, "#ffb347", 1.6)
    for sx in (-58.42, 58.42):
        for dz in (13.1, -24.6):
            screw(v, cx + sx, cz + dz)


def plunger(v, cx_glass, cz_glass, label="VEILLE"):
    x, z = cx_glass - 38.8, cz_glass - 50.1
    v.circle(x, z, 3.5, BRASS, "#7a5f22", 1.0)
    v.text(x, z - 9, label, 8.5 * v.s / 2.4, SILK, ls=1.5)
    return x, z


def grille(v, cx, cz, flange=40):
    """Grille emboutie : collerette Ø80 (supposée), dôme perforé dans le perçage Ø71."""
    v.circle(cx, cz, flange, "#202225", "#000", 1.4)
    v.circle(cx, cz, 35.5, "url(#dome)", "#3a3d42", 0.8)
    p = 3.6
    rows = int(35 / (p * 0.866)) + 1
    dots = []
    for j in range(-rows, rows + 1):
        z = j * p * 0.866
        off = (p / 2) if j % 2 else 0
        for i in range(-12, 13):
            x = i * p + off
            if x * x + z * z < 33.0 ** 2:
                dots.append('<circle cx="%.1f" cy="%.1f" r="%.2f"/>' % (v.X(cx + x), v.Y(cz + z), 1.05 * v.s))
    v.add('<g fill="#07080a">%s</g>' % "".join(dots))


def band_dial(v, x0, x1, z, blocks=("5A", "6C", "7A", "8B", "9D", "10B", "11A", "12C", "13F")):
    """Échelle décorative de la bande III, sérigraphiée comme un cadran de tuner."""
    v.line(x0, z, x1, z, SILK, 1.0)
    n = 40
    for i in range(n + 1):
        x = x0 + (x1 - x0) * i / n
        v.line(x, z, x, z + (3.0 if i % 5 == 0 else 1.6), SILK, 0.8)
    for i, b in enumerate(blocks):
        x = x0 + (x1 - x0) * i / (len(blocks) - 1)
        v.text(x, z + 5.5, b, 6.5 * v.s / 2.4, SILK)
    v.text((x0 + x1) / 2, z - 6.5, "BANDE III · 174 — 240 MHz", 6.5 * v.s / 2.4, SILK, ls=1.2)
    # aiguille
    xa = x0 + (x1 - x0) * 0.75
    v.line(xa, z - 2, xa, z + 7, "#ff7a3a", 1.6)


def antenna_front(v, x, z0, length=132):
    v.rect(x - 4, z0, 8, 6, "url(#chrome)", "#666", 0.8)
    v.rect(x - 4, z0 + 6, 8, length - 6, "url(#chrome)", "#777", 0.8)
    v.circle(x, z0 + length, 2.5, "url(#chrome)", "#777", 0.8)


def antenna_side(v, y, z0, length=153, ang=90):
    """Antenne repliée, dressée (ang = 90°) ou inclinée vers l'arrière ; dessinée comme un polygone
    pour que le dégradé chromé s'applique quelle que soit l'orientation."""
    a = math.radians(ang)
    dy, dz = math.cos(a), math.sin(a)
    ny, nz = -dz * 4, dy * 4
    pts = [(y + ny, z0 + nz), (y - ny, z0 - nz), (y + length * dy - ny, z0 + length * dz - nz), (y + length * dy + ny, z0 + length * dz + nz)]
    v.poly(pts, "url(#chrome)", "#777", 0.8)
    v.circle(y + length * dy, z0 + length * dz, 2.5, "url(#chrome)", "#777", 0.8)
    v.circle(y, z0, 5, "url(#chrome)", "#666", 0.8)


def ghost(v, x, z, w, h, label, col="#2f6fb0"):
    """Composant interne en pointillés (vue de profil)."""
    v.rect(x, z, w, h, "none", col, 1.0, extra='stroke-dasharray="4 3" opacity="0.85"')
    v.text(x + w / 2, z + h / 2 - 3, label, 9.5, col, font=FONT)


def ghost_poly(v, pts, label, lx, lz, col="#2f6fb0"):
    v.poly(pts, "none", col, 1.0, 'stroke-dasharray="4 3" opacity="0.85"')
    v.text(lx, lz, label, 9.5, col, font=FONT)


# ---------------------------------------------------------------------------------------------
# Concepts
# ---------------------------------------------------------------------------------------------
def concept_tuner(vf, vs):
    """« Tuner 1975 » : boîte basse et large, façade verticale, fourreau en bois (dessus + côtés)."""
    W, H, D, t, w = 256, 120, 125, 2, 12
    # Face : fourreau bois en U renversé, façade FR4 en retrait.
    vf.path([("M", 0, 0), ("L", 0, H - 8), ("Q", 0, H, 8, H), ("L", W - 8, H), ("Q", W, H, W, H - 8), ("L", W, 0), ("Z",)], "url(#woodv)", WOOD_D, 1.4)
    vf.rect(w, H - w, W - 2 * w, w - 0.01, "url(#wood)", "none", 0)
    vf.rect(w, t, W - 2 * w, H - w - t, FR4, "#000", 1.2)
    vf.rect(w, 0, W - 2 * w, t, "#2a2e2c", "#000", 0.8)
    for x in (w + 10, W - w - 10):
        vf.rect(x - 9, -4, 18, 4, "#222", "#000", 0.6)
    gz = 63
    grille(vf, 62, gz)
    gx = 170
    screen(vf, gx, gz)
    px, pz = plunger(vf, gx, gz)
    band_dial(vf, 24, 104, 11)
    vf.text(W - w - 14, 8, "RADIO-RÉVEIL DAB+", 8.5 * vf.s / 2.4, SILK, anchor="end", ls=2.5, weight="bold")
    for x, z in ((w + 5, t + 5), (W - w - 5, t + 5), (w + 5, H - w - 5), (W - w - 5, H - w - 5)):
        screw(vf, x, z, 2.2)
    antenna_front(vf, 28, H, 153)
    vf.dimH(0, W, 0, "%d mm" % W, 34)
    vf.dimV(0, H, W, "%d mm" % H, 30)
    # Profil (y = profondeur vers la droite, l'avant à gauche)
    vs.path([("M", 0, 0), ("L", 0, H - 8), ("Q", 0, H, 8, H), ("L", D - 8, H), ("Q", D, H, D, H - 8), ("L", D, 0), ("Z",)], "url(#wood)", WOOD_D, 1.4)
    vs.rect(0, 0, D, -4, "#222", "#000", 0.6)
    vs.rect(-0.01, t, 4, H - w - t, FR4, "#000", 0.8)
    ghost(vs, 6, 5, 24, 88, "Disco")
    ghost(vs, 6, 23, 42, 80, "", "#8a4b2a")
    vs.text(40, 62, "HP", 9.5, "#8a4b2a")
    ghost(vs, 70, 2, 40, 29, "IRM-30", "#b03030")
    ghost(vs, 40, 50, 68, 12, "ESP32 (étagère)", "#2f8f5a")
    ghost(vs, 70, 90, 45, 14, "dongle", "#6a3fb0")
    antenna_side(vs, D - 10, H)
    vs.dimH(0, D, 0, "%d mm" % D, 34)
    return dict(
        nom="A · Tuner 1975",
        sous="boîte basse et large, façade verticale, fourreau en bois",
        dims=(W, D, H),
        notes=[
            ("Esprit", "Tuner hi-fi des années 70 (Braun, Revox, Marantz) : façade noire verticale à l'échelle de la bande III sérigraphiée comme un cadran, fourreau en bois en U."),
            ("Fabrication", "Fourreau : 3 planches de 12 mm, coupes droites + congé r 8. Façade, fond et dos en FR4 JLC. Rien d'incliné : le plus simple des quatre."),
            ("Implantation", "Carte debout derrière la façade, HP à côté. Derrière : IRM-30 au sol à droite, ESP32 sur une étagère FR4, dongle en haut à gauche près de l'antenne. Une cloison FR4 cuivrée sépare la gauche (DAB, HP) de la droite (secteur, ESP32)."),
            ("Pour", "Lecture de face depuis le lit, très stable, beaucoup de place derrière, embase C8 et antenne au dos comme sur un vrai poste."),
            ("Contre", "Plus grand que la version actuelle (≈ 3,8 L) ; silhouette sage."),
        ])


def concept_hublot(vf, vs):
    """« Hublot » : cadre obrond en bois lamellé (tranches 2D), façade FR4 plate, esprit TV space-age."""
    W, H, D, ring, rr = 292, 150, 115, 18, 58
    def obround(v, x0, z0, x1, z1, r, fill, stroke, sw):
        v.path([("M", x0 + r, z0), ("L", x1 - r, z0), ("A", r, 0, 0, x1, z0 + r), ("L", x1, z1 - r), ("A", r, 0, 0, x1 - r, z1),
                ("L", x0 + r, z1), ("A", r, 0, 0, x0, z1 - r), ("L", x0, z0 + r), ("A", r, 0, 0, x0 + r, z0), ("Z",)], fill, stroke, sw)
    obround(vf, 0, 0, W, H, rr, "url(#woodv)", WOOD_D, 1.4)
    obround(vf, ring, ring, W - ring, H - ring, rr - ring, FR4, "#000", 1.2)
    vf.rect(W / 2 - 60, -6, 120, 6, "url(#wood)", WOOD_D, 1.0)
    gz = 82
    grille(vf, 78, gz)
    gx = 190
    screen(vf, gx, gz)
    plunger(vf, gx, gz)
    vf.text(78, 30, "DAB+ · BLUETOOTH", 7.5 * vf.s / 2.4, SILK, ls=2)
    vf.text(gx, 120, "RADIO-RÉVEIL", 9 * vf.s / 2.4, SILK, ls=4, weight="bold")
    antenna_front(vf, 40, H - 12, 153)
    vf.dimH(0, W, -6, "%d mm" % W, 34)
    vf.dimV(0, H, W, "%d mm" % H, 30)
    # Profil : tranches de bois visibles, façade en retrait de 6 mm, socle incliné de 8°.
    n = 5
    for i in range(n):
        y0 = i * D / n
        vs.rect(y0, 0, D / n, H, "url(#wood)", WOOD_D, 1.0, r=0)
    vs.rect(6, ring, 2, H - 2 * ring, FR4, "#000", 0.8)
    vs.rect(D / 2 - 45, -6, 90, 6, "url(#wood)", WOOD_D, 1.0)
    ghost(vs, 8, 26, 24, 88, "Disco")
    ghost(vs, 8, 42, 42, 80, "", "#8a4b2a")
    vs.text(42, 80, "HP", 9.5, "#8a4b2a")
    ghost(vs, 64, 20, 40, 29, "IRM-30", "#b03030")
    ghost(vs, 34, 58, 70, 12, "ESP32", "#2f8f5a")
    ghost(vs, 60, 105, 45, 14, "dongle", "#6a3fb0")
    antenna_side(vs, D - 12, H)
    vs.dimH(0, D, -6, "%d mm" % D, 34)
    return dict(
        nom="B · Hublot",
        sous="cadre obrond en bois lamellé, façade plate, esprit space-age",
        dims=(W, D, H),
        notes=[
            ("Esprit", "Téléviseur portable des années 60-70 (Brionvega, JVC) : un grand cadre arrondi en bois qui entoure une façade noire, posé sur un socle."),
            ("Fabrication", "Cadre en 5 tranches de 23 mm découpées en 2D (contour obrond + évidement), collées : on retrouve l'idée des tranches, en anneau. Façade et dos FR4 logés en feuillure."),
            ("Implantation", "Comme A : carte et HP derrière la façade, IRM-30 au sol au dos, ESP32 sur étagère, dongle en haut près de l'antenne, cloison FR4 entre gauche et droite."),
            ("Pour", "Silhouette la plus forte et la plus « rétro-futuriste », très belle en bois clair ; aucune pièce inclinée."),
            ("Contre", "Le plus large et le plus volumineux (≈ 5 L) ; usinage des tranches plus long."),
        ])


def concept_totem(vf, vs):
    """« Totem » : colonne verticale, petite emprise sur la table de nuit."""
    W, H, Db, Dt, t, w = 150, 240, 115, 100, 2, 12
    tilt = (Db - Dt)
    vf.rect(0, 0, w, H, "url(#woodv)", WOOD_D, 1.4)
    vf.rect(W - w, 0, w, H, "url(#woodv)", WOOD_D, 1.4)
    vf.rect(w, 0, W - 2 * w, H, FR4, "#000", 1.2)
    vf.rect(w, H - t, W - 2 * w, t, "#2a2e2c", "#000", 0.8)
    gx = W / 2 + 0.6
    sz = H - 15 - 30.15
    screen(vf, gx, sz)
    plunger(vf, gx, sz)
    gz = 98
    grille(vf, W / 2, gz)
    vf.text(W / 2, 40, "RADIO-RÉVEIL", 9 * vf.s / 2.4, SILK, ls=4, weight="bold")
    vf.text(W / 2, 28, "DAB+ · BLUETOOTH · WI-FI", 6.5 * vf.s / 2.4, SILK, ls=1.5)
    for z in (12, 16, 20):
        vf.line(30, z, W - 30, z, "#3a3f3c", 1.2)
    antenna_front(vf, W - 26, H, 153)
    vf.dimH(0, W, 0, "%d mm" % W, 34)
    vf.dimV(0, H, W, "%d mm" % H, 30)
    # Profil : joue trapézoïdale (façade inclinée de ~3,5° vers l'arrière).
    vs.poly([(0, 0), (Db, 0), (Db, H), (tilt, H)], "url(#woodv)", WOOD_D, 1.4)
    vs.poly([(0, 0), (2, 0), (tilt + 2, H), (tilt, H)], FR4, "#000", 0.8)
    ghost(vs, 18, 137, 24, 88, "Disco")
    ghost(vs, 10, 58, 42, 80, "", "#8a4b2a")
    vs.text(31, 98, "HP", 9.5, "#8a4b2a")
    ghost(vs, 60, 2, 40, 29, "IRM-30", "#b03030")
    ghost(vs, 90, 40, 12, 82, "", "#2f8f5a")
    vs.text(96, 30, "ESP32", 9.5, "#2f8f5a")
    ghost(vs, 55, 150, 40, 22, "dongle", "#6a3fb0")
    antenna_side(vs, Db - 10, H)
    vs.dimH(0, Db, 0, "%d mm" % Db, 34)
    return dict(
        nom="C · Totem",
        sous="colonne verticale, petite emprise sur la table de nuit",
        dims=(W, Db, H),
        notes=[
            ("Esprit", "Une colonne sobre, écran en haut à hauteur des yeux, grille au milieu, bandeau sérigraphié en bas ; deux joues en bois sur toute la hauteur."),
            ("Fabrication", "Deux joues de 12 mm en trapèze (2D), façade, dos, dessus et fond en FR4. Façade à peine inclinée (3,5°)."),
            ("Implantation", "Haut : carte et dongle (antenne au dos du dessus). Milieu : HP. Bas : IRM-30 et C8 au dos, ESP32 debout au dos à mi-hauteur, séparé du DAB par une étagère FR4 cuivrée."),
            ("Pour", "Seulement 150 × 115 mm sur la table de nuit ; écran le plus haut, le plus lisible depuis le lit ; le HP rayonne au-dessus de la table."),
            ("Contre", "240 mm de haut ; moins stable (base lestée par l'IRM-30) ; DAB et ESP32 plus proches que dans A et B."),
        ])


def concept_console(vf, vs):
    """« Console » : joues bois façon Minimoog, pupitre incliné, rebord avant en bois."""
    W, D, H, w = 270, 160, 120, 16
    lip, a = 30, math.radians(38)
    L = 128
    y1, z1 = 22 + L * math.cos(a), lip + L * math.sin(a)
    # Face : le pupitre apparaît raccourci (sin 38°) ; ses éléments sont dessinés en coordonnées
    # « pupitre » (z = lip + s, s le long de la pente) puis comprimés verticalement autour de z = lip.
    vf.rect(0, 0, w, z1, "url(#woodv)", WOOD_D, 1.4)
    vf.rect(W - w, 0, w, z1, "url(#woodv)", WOOD_D, 1.4)
    vf.rect(w, 0, W - 2 * w, lip, "url(#wood)", WOOD_D, 1.2)
    vf.rect(w, lip, W - 2 * w, z1 - lip, FR4, "#000", 1.2)
    k = math.sin(a)
    g0 = len(vf.out)
    gs = lip + 84                      # verre : bord haut à 14 mm du haut du pupitre
    grille(vf, 75, gs)
    screen(vf, 186, gs)
    plunger(vf, 186, gs)
    vf.text(75, lip + 14, "RADIO-RÉVEIL DAB+", 8.5 * vf.s / 2.4, SILK, ls=3, weight="bold")
    inner = "".join(vf.out[g0:])
    del vf.out[g0:]
    cy = vf.Y(lip)
    vf.add('<g transform="translate(0,%.1f) scale(1,%.4f) translate(0,%.1f)">%s</g>' % (cy, k, -cy, inner))
    vf.text(W / 2, 13, "MODÈLE  D · A · B", 8 * vf.s / 2.4, "#3b2814", ls=1)
    antenna_front(vf, W - 34, z1, 153)
    vf.dimH(0, W, 0, "%d mm" % W, 34)
    vf.dimV(0, z1, W, "%d mm" % round(z1), 30)
    # Profil : joue façon Minimoog, arrière arrondi.
    vs.path([("M", 0, 0), ("L", 0, lip), ("L", 22, lip), ("L", y1, z1), ("L", D - 30, z1), ("A", 30, 0, 1, D, z1 - 30), ("L", D, 0), ("Z",)],
            "url(#wood)", WOOD_D, 1.4)
    vs.poly([(22, lip), (y1, z1), (y1 + 1.6, z1 - 2), (23.5, lip - 1.2)], FR4, "#000", 0.8)
    c = math.cos(a)
    s0, s1 = 26, 114                  # PCB de la carte le long du pupitre
    ghost_poly(vs, [(22 + s0 * c, lip + s0 * k), (22 + s1 * c, lip + s1 * k),
                    (22 + s1 * c + 24 * k, lip + s1 * k - 24 * c), (22 + s0 * c + 24 * k, lip + s0 * k - 24 * c)],
               "Disco", 82, 66)
    ghost(vs, 95, 2, 40, 29, "IRM-30", "#b03030")
    ghost(vs, 60, 3, 68, 12, "", "#2f8f5a")
    vs.text(64, 18, "ESP32", 9.5, "#2f8f5a")
    ghost(vs, 110, 70, 40, 14, "dongle", "#6a3fb0")
    antenna_side(vs, D - 18, z1)
    vs.dimH(0, D, 0, "%d mm" % D, 34)
    return dict(
        nom="D · Console",
        sous="joues bois façon Minimoog, pupitre incliné à 38°",
        dims=(W, D, round(z1)),
        notes=[
            ("Esprit", "Le Minimoog : grosses joues en bois au profil arrondi, pupitre noir incliné, rebord avant en bois qui porte le nom du modèle."),
            ("Fabrication", "Joues de 16 mm découpées en 2D (profil avec congé arrière r 30), rebord et dessus en bois, pupitre et fond FR4. Évolution directe de la version actuelle."),
            ("Implantation", "HP et carte sur le pupitre, ESP32 et IRM-30 au sol à l'arrière, dongle en haut à l'arrière près de l'antenne ; cloison FR4 entre gauche et droite."),
            ("Pour", "L'esthétique synthé la plus marquée ; bois très présent ; pupitre agréable à toucher."),
            ("Contre", "Écran tourné vers le plafond : moins lisible allongé ; le plus profond (≈ 4,7 L)."),
        ])


# ---------------------------------------------------------------------------------------------
# Planches
# ---------------------------------------------------------------------------------------------
def wrap(text, n):
    words, lines, cur = text.split(), [], ""
    for wd in words:
        if len(cur) + len(wd) + 1 > n:
            lines.append(cur); cur = wd
        else:
            cur = (cur + " " + wd).strip()
    return lines + [cur]


def board(fn, name, s):
    vf = View(70, 690, s)
    vs = View(70 + 300 * s + 60, 690, s)
    info = fn(vf, vs)
    W, D, H = info["dims"]
    vol = W * D * H / 1e6
    x0 = 1240
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="1720" height="800" viewBox="0 0 1720 800">', DEFS,
           '<rect width="1720" height="800" fill="#f3f1ec"/>',
           '<text x="70" y="770" font-family="%s" font-size="13" fill="%s">Vue de face</text>' % (FONT, MUTED),
           '<text x="%.0f" y="770" font-family="%s" font-size="13" fill="%s">Profil (avant à gauche) — pointillés : implantation</text>' % (vs.ox, FONT, MUTED)]
    out += vf.out + vs.out
    out.append('<rect x="%d" y="30" width="450" height="740" rx="10" fill="#ffffff" stroke="#ddd8cf"/>' % (x0 - 20))
    out.append('<text x="%d" y="78" font-family="%s" font-size="30" font-weight="bold" fill="%s">%s</text>' % (x0, FONT, INK, info["nom"]))
    out.append('<text x="%d" y="104" font-family="%s" font-size="14" fill="%s">%s</text>' % (x0, FONT, MUTED, info["sous"]))
    out.append('<text x="%d" y="140" font-family="%s" font-size="17" fill="%s">%d × %d × %d mm  ·  ≈ %.1f L</text>' % (x0, FONT, INK, W, D, H, vol))
    y = 180
    for head, body in info["notes"]:
        out.append('<text x="%d" y="%d" font-family="%s" font-size="14" font-weight="bold" fill="%s">%s</text>' % (x0, y, FONT, INK, head))
        y += 20
        for ln in wrap(body, 52):
            out.append('<text x="%d" y="%d" font-family="%s" font-size="13" fill="#3a3a3e">%s</text>' % (x0, y, FONT, ln))
            y += 18
        y += 12
    out.append("</svg>")
    svg = os.path.join(OUT, "maquette_%s.svg" % name)
    with open(svg, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    subprocess.run(["rsvg-convert", "-o", svg[:-4] + ".png", svg], check=True)
    return info


def current_front(v):
    """Version actuelle (coin à 55°), vue de face : la façade apparaît raccourcie (sin 55°)."""
    W, H = 263.5, 108
    v.rect(0, 0, 15, H, "url(#woodv)", WOOD_D, 1.2)
    v.rect(W - 15, 0, 15, H, "url(#woodv)", WOOD_D, 1.2)
    v.rect(15, 0, W - 30, H, FR4, "#000", 1.2)
    g0 = len(v.out)
    grille(v, 65, 65)
    screen(v, 183.6, 65)
    inner = "".join(v.out[g0:])
    del v.out[g0:]
    k = math.sin(math.radians(55))
    cy = v.Y(0)
    v.add('<g transform="translate(0,%.1f) scale(1,%.4f) translate(0,%.1f)">%s</g>' % (cy, k, -cy, inner))


def comparatif(infos):
    s = 1.18
    out = ['<svg xmlns="http://www.w3.org/2000/svg" width="1720" height="640" viewBox="0 0 1720 640">', DEFS,
           '<rect width="1720" height="640" fill="#f3f1ec"/>',
           '<text x="40" y="44" font-family="%s" font-size="24" font-weight="bold" fill="%s">Quatre silhouettes, vues de face à la même échelle</text>' % (FONT, INK)]
    x = 40
    fns = [(current_front, "Actuelle · coin à 55°", (263.5, 104, 108))] + [(f, i["nom"], i["dims"]) for f, i in infos]
    for fn, nom, dims in fns:
        v = View(x, 550, s)
        if fn is current_front:
            fn(v)
        else:
            dummy = View(-5000, -5000, s)
            fn(v, dummy)
            v.out = [o for o in v.out if "stroke-dasharray" not in o]
            v.out = [o for o in v.out if 'fill="%s" text-anchor="middle"' % MUTED not in o and "<g stroke=\"%s\"" % MUTED not in o]
        out += v.out
        out.append('<text x="%.0f" y="600" font-family="%s" font-size="15" font-weight="bold" fill="%s">%s</text>' % (x, FONT, INK, nom))
        out.append('<text x="%.0f" y="620" font-family="%s" font-size="12" fill="%s">%d × %d × %d mm</text>' % (x, FONT, MUTED, *dims))
        x += dims[0] * s + 40
    out.append("</svg>")
    svg = os.path.join(OUT, "maquettes_comparatif.svg")
    with open(svg, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    subprocess.run(["rsvg-convert", "-o", svg[:-4] + ".png", svg], check=True)


if __name__ == "__main__":
    infos = []
    for fn, name, s in ((concept_tuner, "A_tuner", 2.1), (concept_hublot, "B_hublot", 1.95), (concept_totem, "C_totem", 1.55), (concept_console, "D_console", 2.1)):
        infos.append((fn, board(fn, name, s)))
    comparatif(infos)
    print("ok")
