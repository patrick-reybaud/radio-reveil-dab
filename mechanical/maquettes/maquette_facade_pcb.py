#!/usr/bin/env python3
"""Maquette à l'échelle de la façade en PCB (FR4, vernis noir, ENIG) du radio-réveil Tuner 1975.

Écrit maquette_facade_pcb.svg dans le dossier donné en argument (par défaut : celui du script).
Les cotes viennent de controle_mecanique.json (base 159 mm et variante basse 129 mm) ; l'ouverture
Ø11,5 devant le bouton B1 et son capuchon rouge sont supposés dans les deux hauteurs.

    python3 maquette_facade_pcb.py [dossier] && rsvg-convert -o maquette_facade_pcb.png maquette_facade_pcb.svg
"""
import math
import os
import sys

S = 5.0                      # px par mm
LARG = 260.5                 # largeur hors tout du bois
T_W, RB, GAP = 18.0, 7.0, 0.5
SPK = (62.0, 71.13)          # axe du haut-parleur
SPK_CUT = 71.0
SPK_HOLE = 84.0 / 2 / math.sqrt(2)
WIN = (123.85, 40.97, 231.35, 101.27, 8.09)   # fenêtre de l'écran : x0, z0, x1, z1, rayon
GLASS_R = 7.79
SCR_X = (177.6 - 58.25, 177.6 + 58.25)        # vis de l'écran
SCR_Z = (46.27, 83.77)
B1 = (140.35, 19.77)         # bouton B1 de la Discovery, ouverture Ø11,5
STRIP = 31.5                 # filet au-dessus du bandeau de commande
BAND = 116.0                 # filet sous le cadran (version haute)

GOLD, GOLD_HI = "#d8b56a", "#f0d898"
WHITE = "#f1efe8"
BLACK = "#0b0b0d"
SANS = "Helvetica Neue, Helvetica, Arial, sans-serif"
FUT = "Futura, Avenir Next, Helvetica, sans-serif"

BLOCKS = []
for n, f in ((5, 174.928), (6, 181.936), (7, 188.928), (8, 195.936), (9, 202.928), (10, 209.936), (11, 216.928), (12, 223.936)):
    BLOCKS += [("%d%s" % (n, c), f + 1.712 * i) for i, c in enumerate("ABCD")]
BLOCKS += [("13" + c, f) for c, f in zip("ABCDEF", (230.784, 232.496, 234.208, 235.776, 237.488, 239.200))]


def facade(pid, haut, texture="sillons", grille="metal"):
    """Une vue de face complète, origine en haut à gauche du bois, pieds compris."""
    tall = haut >= 150
    W = LARG
    px0, px1, pz0, pz1 = T_W - RB + GAP, W - T_W + RB - GAP, GAP, haut - T_W + RB - GAP
    band = BAND if tall else pz1
    o = []
    a = o.append

    def X(x):
        return round(x * S, 2)

    def Y(z):
        return round((haut - z) * S, 2)

    def line(x1, z1, x2, z2, w, col, extra=""):
        a('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%.2f" %s/>' % (X(x1), Y(z1), X(x2), Y(z2), col, w * S, extra))

    def text(x, z, s, size, col=WHITE, anchor="middle", font=SANS, sp=0.0, weight="500"):
        a('<text x="%s" y="%s" font-family="%s" font-size="%.2f" font-weight="%s" letter-spacing="%.2f" text-anchor="%s" fill="%s">%s</text>'
          % (X(x), Y(z), font, size * S, weight, sp * S, anchor, col, s))

    def tex_shapes(col, op=1.0):
        g = ['<g fill="none" stroke="%s" stroke-opacity="%.3f" stroke-width="%.2f">' % (col, op, 0.8 * S)]
        if texture == "sillons":
            r = 38.6
            while r < 215:
                g.append('<circle cx="%s" cy="%s" r="%.2f"/>' % (X(SPK[0]), Y(SPK[1]), r * S))
                r += 1.6
        elif texture == "stries":
            z = STRIP + 1.2
            while z < band:
                g.append('<line x1="%s" y1="%s" x2="%s" y2="%s"/>' % (X(px0), Y(z), X(px1), Y(z)))
                z += 1.6
        g.append("</g>")
        return "".join(g)

    def wedge(ang, half, R=270.0):
        a0, a1 = math.radians(ang - half), math.radians(ang + half)
        p0 = (SPK[0] + R * math.cos(a0), SPK[1] + R * math.sin(a0))
        p1 = (SPK[0] + R * math.cos(a1), SPK[1] + R * math.sin(a1))
        return "M%s,%s L%s,%s A%s,%s 0 0 0 %s,%s Z" % (X(SPK[0]), Y(SPK[1]), X(p0[0]), Y(p0[1]), R * S, R * S, X(p1[0]), Y(p1[1]))

    def screw(x, z):
        hexa = " ".join("%.2f,%.2f" % (X(x) + 1.44 * S * math.cos(math.radians(60 * k + 15)), Y(z) + 1.44 * S * math.sin(math.radians(60 * k + 15))) for k in range(6))
        a('<circle cx="%s" cy="%s" r="%.2f" fill="#17171a" stroke="#34343a" stroke-width="%.2f"/>' % (X(x), Y(z), 2.75 * S, 0.14 * S))
        a('<circle cx="%s" cy="%s" r="%.2f" fill="none" stroke="#26262b" stroke-width="%.2f"/>' % (X(x), Y(z), 2.15 * S, 0.12 * S))
        a('<polygon points="%s" fill="#040405"/>' % hexa)

    # --- définitions propres à cette vue
    a("<defs>")
    a('<clipPath id="%s-main"><rect x="%s" y="%s" width="%s" height="%s"/></clipPath>' % (pid, X(px0), Y(band), X(px1 - px0), round((band - STRIP) * S, 2)))
    a('<mask id="%s-tex" maskUnits="userSpaceOnUse" x="0" y="0" width="%s" height="%s">%s</mask>' % (pid, X(W), round(haut * S, 2), tex_shapes("white")))
    a('<filter id="%s-blur" filterUnits="userSpaceOnUse" x="%s" y="%s" width="%s" height="%s"><feGaussianBlur stdDeviation="%s"/></filter>'
      % (pid, -60 * S, -60 * S, (W + 120) * S, (haut + 120) * S, 6 * S))
    a('<radialGradient id="%s-dome" gradientUnits="userSpaceOnUse" cx="%s" cy="%s" r="%s"><stop offset="0" stop-color="#3d4045"/><stop offset="0.7" stop-color="#1c1d20"/><stop offset="1" stop-color="#0c0c0e"/></radialGradient>'
      % (pid, X(SPK[0] - 9), Y(SPK[1] + 11), 44 * S))
    a("</defs>")

    # --- bois : dessus posé sur les côtés, arêtes hautes r 8
    r8 = 8 * S
    a('<path d="M0,%s L0,%s A%s,%s 0 0 1 %s,0 L%s,0 A%s,%s 0 0 1 %s,%s L%s,%s Z" fill="url(#chene-h)"/>'
      % (Y(0), r8, r8, r8, r8, X(W) - r8, r8, r8, X(W), r8, X(W), Y(0)))
    for x in (0, W - T_W):
        a('<rect x="%s" y="%s" width="%s" height="%s" fill="url(#chene-v)"/>' % (X(x), Y(haut - T_W), X(T_W), round((haut - T_W) * S, 2)))
        a('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="#7b5a34" stroke-width="1" stroke-opacity="0.7"/>' % (X(x), Y(haut - T_W), X(x + T_W), Y(haut - T_W)))
    for x in (33.0, 227.5):
        a('<path d="M%s,%s h%s l%s,%s h%s Z" fill="#141416"/>' % (X(x - 7.5), Y(0), X(15), -1.5 * S, 8 * S, -12 * S))

    # --- panneau : cuivre plein sous vernis noir
    a('<rect x="%s" y="%s" width="%s" height="%s" fill="%s"/>' % (X(px0), Y(pz1), X(px1 - px0), round((pz1 - pz0) * S, 2), BLACK))
    a('<rect x="%s" y="%s" width="%s" height="%s" fill="url(#gloss)"/>' % (X(px0), Y(pz1), X(px1 - px0), round((pz1 - pz0) * S, 2)))
    # texture ton sur ton : cuivre gravé sous le vernis, visible surtout dans les reflets
    if texture in ("sillons", "stries"):
        a('<g clip-path="url(#%s-main)">' % pid)
        a(tex_shapes("#ffffff", 0.05))
        a('<g mask="url(#%s-tex)">' % pid)
        if texture == "sillons":
            a('<path d="%s" fill="#fff" fill-opacity="0.27" filter="url(#%s-blur)"/>' % (wedge(32, 11), pid))
            a('<path d="%s" fill="#fff" fill-opacity="0.19" filter="url(#%s-blur)"/>' % (wedge(212, 11), pid))
        else:
            a('<rect x="%s" y="%s" width="%s" height="%s" fill="#fff" fill-opacity="0.20" filter="url(#%s-blur)"/>' % (X(px0), Y(band - 12), X(px1 - px0), 16 * S, pid))
        a("</g></g>")
    # ombre de la feuillure
    a('<rect x="%s" y="%s" width="%s" height="%s" fill="none" stroke="#000" stroke-opacity="0.55" stroke-width="%s"/>' % (X(px0), Y(pz1), X(px1 - px0), round((pz1 - pz0) * S, 2), 0.5 * S))

    # --- or (ENIG) : filets, couronne du HP, cadran
    line(16, STRIP, 244.5, STRIP, 0.35, GOLD)
    if tall:
        line(16, BAND, 244.5, BAND, 0.35, GOLD)
    a('<circle cx="%s" cy="%s" r="%s" fill="none" stroke="%s" stroke-width="%s"/>' % (X(SPK[0]), Y(SPK[1]), 37.0 * S, GOLD, 0.45 * S))

    if tall:        # cadran double en bandeau : canaux au-dessus, MHz dessous
        x0, x1, zb = 34.0, 236.3, 129.5
        k = (x1 - x0) / (BLOCKS[-1][1] - BLOCKS[0][1])
        fx = lambda f: x0 + (f - BLOCKS[0][1]) * k
        line(fx(174), zb, fx(240), zb, 0.35, GOLD)
        for name, f in BLOCKS:
            major = name.endswith("A")
            line(fx(f), zb, fx(f), zb + (3.6 if major else 2.0), 0.42 if major else 0.3, GOLD)
            if major:
                text(fx(f), zb + 4.9, name[:-1], 2.9)
        for m in range(175, 241, 5):
            ten = m % 10 == 0
            line(fx(m), zb, fx(m), zb - (2.6 if ten else 1.5), 0.3, GOLD)
            if ten:
                text(fx(m), zb - 5.3, str(m), 2.1)
        text(fx(174) - 2.0, zb + 1.0, "CANAL", 1.9, anchor="end", sp=0.5)
        text(fx(174) - 2.0, zb - 2.6, "MHz", 1.9, anchor="end", sp=0.5)
    else:           # mini-cadran sous le haut-parleur
        x0, x1, zb = 24.0, 100.0, 16.0
        k = (x1 - x0) / (BLOCKS[-1][1] - BLOCKS[0][1])
        fx = lambda f: x0 + (f - BLOCKS[0][1]) * k
        line(x0 - 1.2, zb, x1 + 1.2, zb, 0.35, GOLD)
        for name, f in BLOCKS:
            major = name.endswith("A")
            line(fx(f), zb, fx(f), zb + (2.9 if major else 1.6), 0.4 if major else 0.28, GOLD)
            if major:
                text(fx(f), zb + 4.0, name[:-1], 2.3)
        text(SPK[0], zb - 3.7, "BANDE III  ·  174 – 240 MHz", 1.9, sp=0.55)

    # --- bandeau de commande : légende du bouton, nom, pastille DAB+
    text(B1[0] + 9.2, B1[1] - 0.85, "VEILLE", 2.3, anchor="start", sp=0.75)
    a('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="none" stroke="%s" stroke-width="%s"/>' % (X(225.5), Y(B1[1] + 2.7), X(14.5), 5.4 * S, 1.2 * S, GOLD, 0.32 * S))
    text(232.9, B1[1] - 1.12, "DAB+", 3.1, col=GOLD_HI, font=FUT, sp=0.35, weight="700")
    text(222.4, B1[1] - 1.3, "RADIO-RÉVEIL", 3.6, anchor="end", font=FUT, sp=1.3)

    # --- haut-parleur
    if grille == "metal":
        a('<circle cx="%s" cy="%s" r="%s" fill="#050506"/>' % (X(SPK[0]), Y(SPK[1]), SPK_CUT / 2 * S))
        a('<circle cx="%s" cy="%s" r="%s" fill="url(#%s-dome)"/>' % (X(SPK[0]), Y(SPK[1]), (SPK_CUT / 2 - 0.5) * S, pid))
        a('<circle cx="%s" cy="%s" r="%s" fill="url(#maille)"/>' % (X(SPK[0]), Y(SPK[1]), (SPK_CUT / 2 - 1.6) * S))
    else:           # grille percée directement dans le PCB
        p = 3.4
        for j in range(-12, 13):
            for i in range(-12, 13):
                dx, dz = (i + 0.5 * (j % 2)) * p, j * p * math.sqrt(3) / 2
                if math.hypot(dx, dz) <= 33.6:
                    a('<circle cx="%s" cy="%s" r="%s" fill="#020203" stroke="#2c2c31" stroke-width="%s"/>' % (X(SPK[0] + dx), Y(SPK[1] + dz), 1.2 * S, 0.1 * S))
    for sx in (-1, 1):
        for sz in (-1, 1):
            screw(SPK[0] + sx * SPK_HOLE, SPK[1] + sz * SPK_HOLE)

    # --- écran : verre affleurant dans la fenêtre
    x0, z0, x1, z1, r = WIN
    a('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="#000"/>' % (X(x0), Y(z1), X(x1 - x0), round((z1 - z0) * S, 2), r * S))
    a('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="#07080a" stroke="#1d1e22" stroke-width="%s"/>' % (X(x0 + 0.3), Y(z1 - 0.3), X(x1 - x0 - 0.6), round((z1 - z0 - 0.6) * S, 2), GLASS_R * S, 0.15 * S))
    cx, cz = (x0 + x1) / 2, (z0 + z1) / 2
    a('<rect x="%s" y="%s" width="%s" height="%s" fill="url(#lcd)"/>' % (X(cx - 43.2), Y(cz + 25.9), X(86.4), 51.8 * S))
    text(cx, cz + 1.5, "07:30", 17, col="#f2a93b", font=FUT, weight="500")
    text(cx, cz - 9.0, "FIP", 4.2, col="#e9edf2", font=FUT, sp=1.6)
    line(cx - 30, cz - 15.5, cx + 30, cz - 15.5, 0.3, "#27445c")
    line(cx - 30, cz - 15.5, cx - 2, cz - 15.5, 0.45, "#f2a93b")
    text(cx, cz - 20.3, "DAB+ · 11A · 88 kb/s", 1.9, col="#7f8c99", sp=0.2)
    for x in SCR_X:
        for z in SCR_Z:
            screw(x, z)

    # --- bouton B1 : ouverture Ø11,5 et capuchon rouge
    a('<circle cx="%s" cy="%s" r="%s" fill="#000"/>' % (X(B1[0]), Y(B1[1]), 5.75 * S))
    a('<circle cx="%s" cy="%s" r="%s" fill="url(#rouge)"/>' % (X(B1[0]), Y(B1[1]), 5.5 * S))
    a('<circle cx="%s" cy="%s" r="%s" fill="none" stroke="#000" stroke-opacity="0.35" stroke-width="%s"/>' % (X(B1[0]), Y(B1[1]), 5.5 * S, 0.3 * S))

    # --- vis des panneaux
    for x in (14.5, 130.25, 246.0):
        for z in (4.0, haut - 14.5):
            screw(x, z)
    return "\n".join(o)


def chip(x, y, w, h, body, titre, detail):
    return ('<g transform="translate(%s,%s)"><rect width="%s" height="%s" rx="6" fill="%s"/><svg width="%s" height="%s" viewBox="0 0 %s %s">%s</svg>'
            '<text x="%s" y="%s" font-family="%s" font-size="19" font-weight="600" fill="#1b1b1f">%s</text>'
            '<text x="%s" y="%s" font-family="%s" font-size="15.5" fill="#55555c">%s</text></g>'
            % (x, y, w, h, BLACK, w, h, w, h, body, w + 22, h / 2 - 8, FUT, titre, w + 22, h / 2 + 18, FUT, detail))


def page():
    Wf = LARG * S
    col2 = 80 + Wf + 110
    Wtot, Htot = col2 + 850 + 70, int(176 + 137 * S + 120 + 167 * S + 70)
    o = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">' % (Wtot, Htot, Wtot, Htot)]
    a = o.append
    a("""<defs>
<pattern id="chene-h" patternUnits="userSpaceOnUse" width="160" height="14">
  <rect width="160" height="14" fill="#c6a070"/>
  <path d="M0 4 C 40 2, 80 7, 160 4" stroke="#9c7648" stroke-width="1" fill="none" opacity="0.5"/>
  <path d="M0 10.5 C 50 12, 100 8, 160 11" stroke="#9c7648" stroke-width="0.7" fill="none" opacity="0.4"/>
</pattern>
<pattern id="chene-v" patternUnits="userSpaceOnUse" width="14" height="160">
  <rect width="14" height="160" fill="#c19b6b"/>
  <path d="M4 0 C 2 40, 7 80, 4 160" stroke="#9c7648" stroke-width="1" fill="none" opacity="0.5"/>
  <path d="M10.5 0 C 12 50, 8 100, 11 160" stroke="#9c7648" stroke-width="0.7" fill="none" opacity="0.4"/>
</pattern>
<pattern id="maille" patternUnits="userSpaceOnUse" width="%(w)s" height="%(h)s">
  <circle cx="0" cy="0" r="%(r)s" fill="#050506"/><circle cx="%(w)s" cy="0" r="%(r)s" fill="#050506"/>
  <circle cx="0" cy="%(h)s" r="%(r)s" fill="#050506"/><circle cx="%(w)s" cy="%(h)s" r="%(r)s" fill="#050506"/>
  <circle cx="%(w2)s" cy="%(h2)s" r="%(r)s" fill="#050506"/>
</pattern>
<linearGradient id="gloss" x1="0" y1="0" x2="1" y2="1">
  <stop offset="0" stop-color="#fff" stop-opacity="0.07"/><stop offset="0.45" stop-color="#fff" stop-opacity="0.015"/><stop offset="1" stop-color="#fff" stop-opacity="0.045"/>
</linearGradient>
<linearGradient id="lcd" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#101b25"/><stop offset="1" stop-color="#090e13"/></linearGradient>
<radialGradient id="rouge" cx="0.38" cy="0.32" r="0.8"><stop offset="0" stop-color="#ee4a3c"/><stop offset="0.6" stop-color="#c22318"/><stop offset="1" stop-color="#8a130c"/></radialGradient>
<radialGradient id="lueur" cx="0.5" cy="0.5" r="0.5"><stop offset="0" stop-color="#ffd27a"/><stop offset="0.35" stop-color="#ffb347" stop-opacity="0.75"/><stop offset="1" stop-color="#ff9a2e" stop-opacity="0"/></radialGradient>
</defs>""" % {"w": 2.2 * S, "h": round(2.2 * S * math.sqrt(3), 2), "w2": 1.1 * S, "h2": round(1.1 * S * math.sqrt(3), 2), "r": 0.72 * S})
    a('<rect width="%d" height="%d" fill="#f3f1ec"/>' % (Wtot, Htot))

    def label(x, y, s, size=22, col="#1b1b1f", weight="600", anchor="start"):
        a('<text x="%s" y="%s" font-family="%s" font-size="%s" font-weight="%s" fill="%s" text-anchor="%s">%s</text>' % (x, y, FUT, size, weight, col, anchor, s))

    # colonne de gauche : les deux hauteurs de boîtier
    y1 = 176
    label(80, 70, "Façade en PCB · proposition « sillons et cadran »", 40)
    label(80, 106, "FR4 2 mm, deux couches, vernis noir, finition ENIG, sérigraphie blanche · vue de face à l’échelle, chêne autour", 20, "#55555c", "400")
    label(80, y1 - 14, "Version basse, 129 mm · façade 237,5 × 117 mm", 22)
    a('<g transform="translate(80,%s)">%s</g>' % (y1, facade("bas", 129.0)))
    y2 = y1 + 137 * S + 120
    label(80, y2 - 14, "Version haute, 159 mm · façade 237,5 × 147 mm · le cadran passe en bandeau, canaux au-dessus et MHz dessous", 22)
    a('<g transform="translate(80,%s)">%s</g>' % (y2, facade("haut", 159.0)))

    # colonne de droite : les cinq teintes du procédé
    x = col2
    label(x, y1 - 14, "Les cinq teintes que donne un PCB noir", 26)
    cw, ch, dy = 250, 118, 142
    arcs = "".join('<circle cx="-60" cy="190" r="%s" fill="none" stroke="#fff" stroke-opacity="%.2f" stroke-width="4"/>' % (r, 0.05 + 0.15 * math.exp(-((r - 250) / 45.0) ** 2)) for r in range(120, 420, 8))
    ticks = "".join('<line x1="%s" y1="78" x2="%s" y2="%s" stroke="%s" stroke-width="%s"/>' % (28 + 10.3 * i, 28 + 10.3 * i, 60 if i % 4 == 0 else 68, GOLD, 2.1 if i % 4 == 0 else 1.5) for i in range(13))
    bodies = [
        ('<rect width="250" height="118" fill="url(#gloss)"/>', "Vernis noir sur cuivre plein", "Le fond : noir profond et uni, opaque, relié à la masse"),
        (arcs, "Vernis noir sur cuivre gravé", "Sillons de 35 µm en relief, lisibles dans les reflets"),
        (ticks + '<line x1="22" y1="78" x2="158" y2="78" stroke="%s" stroke-width="1.75"/><rect x="170" y="52" width="64" height="27" rx="6" fill="none" stroke="%s" stroke-width="1.6"/>'
         '<text x="202" y="72" font-family="%s" font-size="16" font-weight="700" text-anchor="middle" fill="%s">DAB+</text>' % (GOLD, GOLD, FUT, GOLD_HI),
         "Or : vernis ouvert sur le cuivre", "Filets, graduations, pastille · traits de 0,3 mm et plus"),
        ('<text x="125" y="54" font-family="%s" font-size="20" font-weight="500" letter-spacing="9" text-anchor="middle" fill="%s">5  6  7  8  9</text>'
         '<text x="125" y="84" font-family="%s" font-size="12.5" font-weight="500" letter-spacing="3" text-anchor="middle" fill="%s">BANDE III · 174 – 240 MHz</text>' % (SANS, WHITE, SANS, WHITE),
         "Sérigraphie blanche", "Chiffres et légendes · 1,5 mm de haut, trait de 0,2 mm"),
        ('<circle cx="78" cy="59" r="11" fill="#9c8a55"/><circle cx="172" cy="59" r="38" fill="url(#lueur)"/><circle cx="172" cy="59" r="11" fill="#ffe2a6"/>'
         '<text x="78" y="100" font-family="%s" font-size="11.5" letter-spacing="2" text-anchor="middle" fill="%s">ÉTEINT</text>'
         '<text x="172" y="100" font-family="%s" font-size="11.5" letter-spacing="2" text-anchor="middle" fill="%s">ALLUMÉ</text>' % (SANS, WHITE, SANS, WHITE),
         "FR4 nu, sans cuivre ni vernis (option)", "Translucide : un voyant luit à travers, sans perçage"),
    ]
    for i, (body, t, d) in enumerate(bodies):
        a(chip(x, y1 + i * dy, cw, ch, body, t, d))

    # variantes de texture : même recadrage du quart haut gauche du haut-parleur
    yv = y1 + 5 * dy + 70
    label(x, yv - 14, "Trois traitements autour du haut-parleur", 26)
    crop = (11.5 * S, (129 - 117.5) * S, 52.5 * S, 46.5 * S)
    for i, (tex, gr, t, d) in enumerate((("sillons", "metal", "A · Sillons", "proposée"), ("stries", "metal", "B · Stries", "plus sage"), ("aucune", "pcb", "C · Grille percée", "sans grille rapportée"))):
        xx = x + i * (crop[2] + 24)
        a('<svg x="%s" y="%s" width="%s" height="%s" viewBox="%s %s %s %s">%s</svg>' % (xx, yv, crop[2], crop[3], crop[0], crop[1], crop[2], crop[3], facade("v%d" % i, 129.0, tex, gr)))
        label(xx, yv + crop[3] + 28, t, 20)
        label(xx, yv + crop[3] + 52, d, 16, "#55555c", "400")

    yn = yv + crop[3] + 120
    label(x, yn, "À retenir", 26)
    notes = ["Textes et or uniquement sur les plages lisses.",
             "Chants des découpes à noircir : le FR4 est jaune pâle.",
             "Face intérieure : cuivre plein, sans motif.",
             "Cales d’écran de 1,6 mm au lieu de 0,6 (FR4 de 2 mm).",
             "Pas, largeurs et corps de texte à régler sur un nuancier",
             "de 100 × 100 mm commandé avant la façade."]
    for i, n in enumerate(notes):
        label(x, yn + 38 + i * 28, ("· " if not n.startswith("de 100") else "  ") + n, 18, "#3a3a40", "400")
    a("</svg>")
    return "\n".join(o)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(out, "maquette_facade_pcb.svg")
    with open(path, "w", encoding="utf-8") as f:
        f.write(page())
    print(path)
