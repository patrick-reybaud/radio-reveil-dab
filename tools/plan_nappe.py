#!/usr/bin/env python3
"""Plan de montage de la nappe shield <-> Audio Kit : écrit docs/montage_nappe.html (et le PDF si
Chrome est là). Les proportions sont exactes, d'après shield_discovery.kicad_pcb (J5, contour) et le
relevé de l'Audio Kit (Workspace_MAPA/MAPA_mechanicals/board/generate.py).

    python3 tools/plan_nappe.py
"""
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "docs" / "montage_nappe.html"
P, W = 2.54, 17.78                       # pas des broches, largeur de la nappe
EDGE = ["3V3", "3V3", "RX0", "TX0", "RST", "IO0", "GND"]        # broches 1, 3 … 13
INNER = ["GND", "IO5", "IO18", "IO23", "IO19", "IO22", "IO21"]  # broches 2, 4 … 14
RED, INK, GREY, PCB, EDGEPCB = "#d1242f", "#1b1f24", "#6b7480", "#e4efe6", "#3d6b4a"


def t(x, y, s, size=2.6, anchor="middle", color=INK, weight=400, rot=None, halo=True):
    r = f' transform="rotate({rot} {x:.2f} {y:.2f})"' if rot is not None else ""
    h = ' stroke="#fff" stroke-width=".9" paint-order="stroke" stroke-linejoin="round"' if halo else ""
    return (f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" text-anchor="{anchor}" fill="{color}" '
            f'font-weight="{weight}"{h}{r}>{s}</text>')


def rect(x, y, w, h, fill="none", stroke=INK, sw=.25, rx=0, extra=""):
    return f'<rect x="{x:.2f}" y="{y:.2f}" width="{w:.2f}" height="{h:.2f}" rx="{rx}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}" {extra}/>'


def line(x1, y1, x2, y2, color=INK, sw=.25, extra=""):
    return f'<line x1="{x1:.2f}" y1="{y1:.2f}" x2="{x2:.2f}" y2="{y2:.2f}" stroke="{color}" stroke-width="{sw}" {extra}/>'


def poly(pts, fill, stroke=GREY, sw=.2, extra=""):
    return f'<polygon points="{" ".join(f"{x:.2f},{y:.2f}" for x, y in pts)}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}" {extra}/>'


def dot(x, y, r, fill, stroke="none", sw=.2):
    return f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"/>'


def svg(w, h, body, x0=0, y0=0, label=""):
    return (f'<svg viewBox="{x0} {y0} {w} {h}" role="img" aria-label="{label}" '
            f'font-family="system-ui,-apple-system,Helvetica,Arial,sans-serif">{"".join(body)}</svg>')


def arrow(x1, y1, x2, y2, color=INK, sw=.4):
    return line(x1, y1, x2, y2, color, sw, 'marker-end="url(#a)"')


DEFS = ('<defs><marker id="a" viewBox="0 0 6 6" refX="5" refY="3" markerWidth="6" markerHeight="6" orient="auto-start-reverse">'
        '<path d="M0 0 6 3 0 6z" fill="context-stroke"/></marker></defs>')


# ---------------------------------------------------------------- 1. la nappe à plat
def flat():
    b = [DEFS]
    cy, xl, xr = 27, 30, 150            # axes des deux fiches ; la longueur est coupée
    top = cy - W / 2
    for i in range(14):                 # fil 14 en haut, fil 1 en bas
        y = cy + W / 2 - .635 - i * 1.27
        c, sw = (RED, 1.0) if i == 0 else ("#b9c0c8", .75)
        for a, z in ((xl - 4.4, 86), (94, xr + 4.4)):
            b.append(line(a, y, z, y, c, sw))
    for x in (87.5, 92.5):
        b.append(f'<path d="M{x} {top - 2} l-1.6 5.5 3.2 5.5 -3.2 5.5 1.6 5.5" fill="none" stroke="{GREY}" stroke-width=".35"/>')
    for x, name in ((xl, "FICHE ESP32"), (xr, "FICHE SHIELD (J5)")):
        b.append(rect(x - 4.4, cy - 11.5, 8.8, 23, "#2b3036", INK, .3, .6))
        b.append(rect(x - 5.7, cy - 2, 1.4, 4, "#2b3036", INK, .3))                    # ergot, à gauche
        b.append(poly([(x - 4.2, cy + 11.3), (x - 1.9, cy + 11.3), (x - 4.2, cy + 9.0)], "#fff", "none"))   # triangle broche 1
        for k in range(7):
            y = cy + 3 * P - k * P
            for col, n in ((-1, 2 * k + 1), (1, 2 * k + 2)):
                b.append(rect(x + col * P / 2 - .55, y - .55, 1.1, 1.1, RED if n == 1 else "#fff", "none"))
        b.append(t(x, cy - 14.2, name, 3.2, weight=700))
        for n, dx, dy in ((1, -7.6, 3 * P), (13, -7.6, -3 * P), (2, 5.4, 3 * P), (14, 5.4, -3 * P)):
            b.append(t(x + dx, cy + dy + .9, str(n), 2.6, "middle" if dx < 0 else "start", RED if n == 1 else INK, 700))
        b.append(t(x - 6.6, cy + .9, "ergot", 2.5, "end"))
    b.append(t(90, cy + W / 2 + 4.2, "fil 1 (rouge) : en bas, du côté du triangle des deux fiches", 2.9, color=RED, weight=700))
    yd = cy + 18.5
    b += [line(xl, cy + 12.2, xl, yd + 1.5, GREY, .2), line(xr, cy + 12.2, xr, yd + 1.5, GREY, .2),
          line(xl, yd, xr, yd, GREY, .3, 'marker-start="url(#a)" marker-end="url(#a)"'), t(90, yd - 1.2, "200 mm", 3.2, weight=700)]
    b.append(t(xl - 4.4, cy + 15, "coupée au ras", 2.5, "end", GREY))
    b.append(t(xr + 4.4, cy + 15, "coupée au ras", 2.5, "start", GREY))
    b.append(t(90, 8, "Les trous des deux fiches vers toi, les deux ergots à gauche", 3.2, weight=700))
    return svg(180, 49, b, 0, 4, "Nappe à plat : les deux fiches sur la même face, ergots du même côté, fil 1 en bas")


# ---------------------------------------------------------------- 2. le shield
def shield():
    X0, Y0 = 100.9, 67.4
    b = [DEFS]
    b.append(f'<path d="M102.4 67.4H165.1L166.6 68.9V74.3L165.1 75.8 163.6 76.8V113.3L165.1 114.3 166.6 115.8V121.1L165.1 122.6H102.4L100.9 121.1V68.9Z" fill="{PCB}" stroke="{EDGEPCB}" stroke-width=".35"/>')
    for x0, n, y in ((142.86 - 9 * P, 10, 70), (146.924, 8, 70), (129.144, 8, 118.26), (152.004, 6, 118.26)):
        b += [dot(x0 + i * P, y, .75, "#d9b24a") for i in range(n)]
    for x, s in ((120.94, "5V IN"), (132.6, "12V IN"), (143.96, "12V&gt;5V"), (155.32, "12V AMP")):
        b += [rect(x - 2.6, 106.6, 10.4, 10.0, "#7fd49a", EDGEPCB, .25, .4), dot(x, 112, 1.7, "#fff", EDGEPCB), dot(x + 5.08, 112, 1.7, "#fff", EDGEPCB),
              t(x + 2.54, 121.6, s, 2.1, halo=False)]
    b += [dot(103, 113.5, 1, "#d9b24a", INK), dot(103, 117.5, 1, "#d9b24a", INK), t(105, 114.4, "TP4", 2.2, "start", weight=700), t(105, 118.4, "TP5", 2.2, "start")]
    # nappe : sort vers la droite, pli à 45°, remonte. Fil 1 en bas, puis à gauche.
    cy, xs, xa = 85.88, 113.6, 117.0
    yt, yb, xb, up = cy - W / 2, cy + W / 2, xa + W, 57.5
    b.append(poly([(xa, yb), (xb, yt), (xb, up), (xa, up)], "#dfe3e8"))
    b.append(poly([(xs - 8.8, yt), (xb, yt), (xa, yb), (xs - 8.8, yb)], "#eef0f3"))
    b.append(poly([(xa, yb), (xb, yt), (xa, yt)], "#cfd5dc", GREY, .2))
    b.append(line(xa, yb, xb, yt, INK, .45, 'stroke-dasharray="1.6 1"'))
    for i in range(1, 14):
        y, x = yb - .635 - i * 1.27, xa + .635 + i * 1.27
        b.append(line(xs, y, xa + yb - y, y, "#b9c0c8", .22))
        b.append(line(x, yb - (x - xa), x, up, "#b9c0c8", .22))
    b.append(f'<path d="M{xs} {yb - .635}H{xa + .635}V{up}" fill="none" stroke="{RED}" stroke-width="1.1"/>')
    # fiche dans J5
    b.append(rect(104.65, 73.05, 9.12, 25.66, "#50575f", INK, .3, .4))
    b.append(rect(104.8, 74.38, 8.8, 23, "#2b3036", INK, .25, .5))
    b.append(rect(113.0, cy - 2.05, 1.5, 4.1, "#ffd33d", INK, .2))
    b.append(poly([(113.4, 97.2), (111.1, 97.2), (113.4, 94.9)], "#fff", "none"))
    for k in range(7):
        y = 93.5 - k * P
        b += [dot(110.48, y, .62, RED if k == 0 else "#fff"), dot(107.94, y, .62, "#fff")]
        b.append(t(103.9, y + .75, INNER[k], 1.95, "end", halo=True))
        b.append(t(115.2, y + .75, EDGE[k], 1.95, "start", RED if k == 0 else INK, 700 if k == 0 else 400))
    b.append(t(109.2, 71.6, "J5", 2.8, weight=700))
    b += [t(127.2, 101.6, "broche 1 = 3V3, en bas à droite de J5", 2.5, "start", RED, 700), line(126.6, 100.8, 112.0, 94.6, RED, .3)]
    b += [t(141, 92.5, "détrompeur à droite,", 2.5, "start"), t(141, 95.5, "vers le milieu du shield", 2.5, "start"), line(140.4, 91.6, 115.0, 86.4, INK, .25)]
    b += [t(141, 80.2, "pli à 45°, contre la fiche :", 2.5, "start", weight=700), t(141, 83.2, "la nappe part à droite,", 2.5, "start"), t(141, 86.2, "puis monte", 2.5, "start"), line(140.4, 79.6, 133.6, 78.4, INK, .25)]
    b += [arrow(125.9, 64.5, 125.9, 58.5, INK, .6), t(137, 61.5, "vers l'ESP32", 2.8, "start", weight=700), t(115.6, 61.5, "fil 1 à gauche", 2.6, "end", RED, 700)]
    return svg(112, 70, b, 78, 54.5, "Shield vu côté composants : J5 à gauche, nappe vers la droite puis pliée vers le haut")


# ---------------------------------------------------------------- 3. l'Audio Kit
def kit():
    H = 68
    b = [DEFS, rect(0, 0, 82, H, PCB, EDGEPCB, .35, 1)]
    Y = lambda y: H - y
    for x, y in ((3.5, 3.5), (78.5, 3.5), (3.5, 64.5), (78.5, 64.5)):
        b.append(dot(x, Y(y), 1.6, "#fff", EDGEPCB, .3))
    b += [rect(30.6, Y(66), 18.8, 24, "#cfd5dc", GREY, .25), rect(30.6, Y(74), 18.8, 8, "#f1e3bd", GREY, .25), t(40, Y(69) + 0, "antenne", 2.4), t(40, Y(53), "ESP32-A1S", 2.4)]
    for c, s in ((52.3, "microSD"), (37.6, "USB"), (23.3, "USB")):
        h = 13 if s == "microSD" else 7.5
        b += [rect(-.5, Y(c) - h / 2, 14 if h > 10 else 5.5, h, "#cfd5dc", GREY, .25), t(15 if h > 10 else 6.4, Y(c) + .9, s, 2.2, "start")]
    for c in (55.2, 44.6):
        b.append(rect(74.5, Y(c) - 3.5, 10, 7, "#2b3036", INK, .25))
    b.append(t(86, Y(49.2), "jacks", 2.4, "start"))
    for i in range(8):
        b += [rect(10.8 + i * 8.4 - 3, Y(4) - 3, 6, 6, "#fff", GREY, .25, .5), dot(10.8 + i * 8.4, Y(4), 1.5, "#2b3036")]
    b.append(t(40.2, Y(9.2), "touches", 2.4))
    cx, hy = 64.6, Y(64.85)
    # nappe qui arrive par le bas, fil 1 à droite
    x0, yend = cx - W / 2, 41
    b.append(poly([(x0, hy - 4), (x0 + W, hy - 4), (x0 + W, yend), (x0, yend)], "#e6e9ed"))
    for i in range(1, 14):
        x = x0 + W - .635 - i * 1.27
        b.append(line(x, hy, x, yend, "#b9c0c8", .22))
    b.append(line(x0 + W - .635, hy, x0 + W - .635, yend, RED, 1.1))
    b.append(rect(cx - 11.5, hy - 4.4, 23, 8.8, "#2b3036", INK, .3, .5))
    b.append(rect(cx - 2, hy - 5.7, 4, 1.4, "#ffd33d", INK, .2))
    b.append(poly([(cx + 11.3, hy - 4.2), (cx + 9, hy - 4.2), (cx + 11.3, hy - 1.9)], "#fff", "none"))
    for i in range(7):
        x = cx + (3 - i) * P
        b += [dot(x, hy - 1.27, .62, RED if i == 0 else "#fff"), dot(x, hy + 1.27, .62, "#fff")]
        b.append(t(x + .75, hy - 6.6, EDGE[i], 1.95, "start", RED if i == 0 else INK, 700 if i == 0 else 400, -90))
        b.append(t(x + .75, hy + 5.3, INNER[i], 1.95, "end", rot=-90))
    b += [t(83.5, -8.3, "broche 1 = 3V3 du coin,", 2.5, "start", RED, 700), t(83.5, -5.2, "à côté du trou de fixation", 2.5, "start", RED, 700), line(83, -7.2, cx + 3 * P + .5, hy - 1.7, RED, .3)]
    b += [t(50.5, -10.2, "ergot vers le", 2.5, "end"), t(50.5, -7.1, "bord de la carte", 2.5, "end"),
          f'<path d="M51.2 -7.8L54 -2.2H{cx - 2.1:.2f}" fill="none" stroke="{INK}" stroke-width=".25"/>']
    b += [arrow(cx, 50.5, cx, 43, INK, .6), t(cx, 54, "la nappe arrive", 2.8, weight=700), t(cx, 57.2, "par le bas, depuis J5", 2.8, weight=700), t(x0 + W + 1.4, 38.2, "fil 1 à droite", 2.6, "start", RED, 700)]
    return svg(124, 83, b, -4, -13.5, "Audio Kit vu côté composants, antenne en haut : fil 1 à droite, ergot vers le bord")


# ---------------------------------------------------------------- 4. bon et mauvais branchements
def cases():
    b = [DEFS]
    data = (("BON", "fil 1 au coin, ergot dehors", 0, 1, "#1a7f37"),
            ("RETOURNÉE", "3,3 V sur IO21 et IO22", 0, -1, RED),
            ("DÉCALÉE", "des broches restent dehors", -1, 1, RED))
    for j, (name, sub, shift, sens, col) in enumerate(data):
        cx, cy = 30 + j * 60, 15
        b.append(f'<path d="M{cx - 22} {cy + 11}V{cy - 6}H{cx + 19}V{cy + 11}" fill="{PCB}" stroke="{EDGEPCB}" stroke-width=".35"/>')
        b.append(dot(cx + 14.3, cy + .4, 1.6, "#fff", EDGEPCB, .3))
        for i in range(7):
            for r in (-1, 1):
                b.append(dot(cx + (i - 3) * P, cy + r * 1.27, .62, "#8a6d1d"))
        sx = cx + shift * P
        b.append(rect(sx - 11.5, cy - 4.4, 23, 8.8, "#2b3036", INK, .3, .5, 'fill-opacity=".82"'))
        b.append(rect(sx - 2, cy - 5.7 if sens > 0 else cy + 4.3, 4, 1.4, "#ffd33d", INK, .2))
        b.append(rect(sx + sens * 9.2 - 1.2, cy + 4.4, 2.4, 6.6, RED, "none"))
        if shift:
            b += [dot(cx + 3 * P, cy + r * 1.27, .8, "#ffd33d", INK) for r in (-1, 1)]
        b.append(t(cx, 33, ("✓ " if col != RED else "✗ ") + name, 3.6, color=col, weight=700, halo=False))
        b.append(t(cx, 37.2, sub, 2.7, halo=False))
    return svg(180, 33, b, 0, 6.5, "Trois branchements sur l'Audio Kit : bon, retourné, décalé")


# ---------------------------------------------------------------- 5. brochage
def pinout():
    role = {"3V3": "alimentation 3,3 V", "GND": "masse", "RX0": "série de secours", "TX0": "série de secours", "IO0": "mode chargeur",
            "RST": "marche / arrêt", "IO5": "CS", "IO18": "SCK", "IO23": "MOSI", "IO19": "PRÊT", "IO22": "MISO", "IO21": "non relié"}
    rows = "".join(f"<tr><td>{2 * k + 1}</td><td><b>{EDGE[k]}</b></td><td>{role[EDGE[k]]}</td><td>{2 * k + 2}</td><td><b>{INNER[k]}</b></td><td>{role[INNER[k]]}</td></tr>"
                   for k in range(7))
    return ('<table><tr><th>Fil</th><th>Rangée du bord</th><th>Rôle</th><th>Fil</th><th>Rangée intérieure</th><th>Rôle</th></tr>' + rows + "</table>")


CSS = """
:root{color-scheme:light}
*{box-sizing:border-box}
body{margin:0;background:#fff;color:#1b1f24;font:15px/1.45 system-ui,-apple-system,"Segoe UI",Helvetica,Arial,sans-serif}
main{max-width:900px;margin:0 auto;padding:24px 20px 48px}
h1{font-size:1.55rem;margin:0 0 .3rem} h2{font-size:1.15rem;margin:1.5rem 0 .4rem;padding-top:.6rem;border-top:1px solid #d0d7de}
p{margin:.4rem 0} ol,ul{padding-left:1.3rem;margin:.4rem 0} li{margin:.22rem 0}
figure{margin:.7rem 0} svg{display:block;width:100%;height:auto} figcaption{font-weight:700;margin-bottom:.2rem}
.regle{border:2px solid #d1242f;border-radius:8px;padding:.5rem .8rem;margin:.6rem 0}
.r{color:#d1242f;font-weight:700} .m{color:#57606a;font-size:.9em}
table{border-collapse:collapse;width:100%;font-size:.93rem;margin:.4rem 0} th,td{border-bottom:1px solid #d0d7de;padding:5px 8px;text-align:left;vertical-align:top} .n{white-space:nowrap}
@page{size:A4;margin:11mm 12mm}
@media print{body{font-size:10.6pt;line-height:1.36} main{padding:0;max-width:none} .page{break-before:page;border-top:0;padding-top:0;margin-top:0} .a svg{width:157mm;margin:auto} .b svg{width:152mm;margin:auto} h2{margin-top:.8rem} figure,table,.regle{break-inside:avoid}}
"""

HTML = f"""<!DOCTYPE html>
<html lang="fr"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Montage de la nappe shield – ESP32</title><style>{CSS}</style></head><body><main>
<h1>Nappe shield – ESP32 : montage et sens</h1>
<p class="m">Tuner 1975. Une nappe par poste, trois identiques pour les trois postes. Proportions exactes, d'après le circuit du shield et le relevé de l'Audio Kit.</p>
<div class="regle"><b>À retenir :</b> le <span class="r">fil rouge (fil 1)</span> va sur la <span class="r">broche 1, un 3V3, aux deux bouts</span>. Sur le shield, le détrompeur l'impose. <b>Sur l'Audio Kit, rien n'empêche de brancher à l'envers</b> : c'est là qu'il faut regarder.</div>

<h2>1. Sertir la nappe</h2>
<figure>{flat()}</figure>
<ol>
<li>Couper <b>210 mm</b> de nappe 14 fils, bouts bien droits. Si le fil 1 n'est pas coloré, marquer un bord au feutre rouge sur toute la longueur.</li>
<li>Poser la nappe à plat, fil rouge vers toi. Placer les deux fiches <b>sur la même face</b>, trous vers toi, <b>les deux ergots à gauche</b>. Le triangle de chaque fiche tombe alors sur le fil rouge.</li>
<li>Vérifier que chaque fil est dans sa rainure, puis serrer bien parallèle à l'étau, doucement, jusqu'au clic des deux côtés.</li>
<li>Couper au ras ce qui dépasse à l'extérieur. Écrire <b>ESP32</b> sur la fiche de gauche et <b>SHIELD</b> sur celle de droite.</li>
</ol>
<p><b>Ne pas monter la bride anti-traction</b>, si elle est fournie : elle replie la nappe par-dessus la fiche et la fait ressortir du mauvais côté.</p>
<p class="m">Si la fiche n'a ni ergot ni triangle : elle est symétrique, la placer dans un sens ou dans l'autre revient au même. Marquer soi-même la broche 1 comme sur le dessin.</p>

<h2>2. Contrôler la nappe seule, à l'ohmmètre</h2>
<ul>
<li>Trou 1 avec trou 1, 2 avec 2, jusqu'à 14 : contact franc. Numéros des trous : dessin ci-dessus.</li>
<li>Aucun contact entre deux fils voisins (1-2, 2-3… 13-14).</li>
</ul>

<h2>À savoir avant de brancher</h2>
<ul>
<li><b>Vis du coin de l'Audio Kit.</b> Sur le modèle, la fiche touche la tête de la vis M3 voisine de la broche 1. Essayer avant de serrer ; au besoin, mettre une vis M2,5 à cet endroit.</li>
<li><b>Essai encore à faire.</b> L'Audio Kit alimenté par ses broches 3V3 n'a pas encore été essayé sur table. Le faire avant de fermer un poste (procédure : <code>docs/cablage_shield_alimentation.html</code>, « Les trois vérifications »).</li>
<li><b>Shield seul d'abord.</b> Le mettre sous tension sans la Discovery ni l'Audio Kit et mesurer 3,3 V sur TP4, comme l'indique son README, avant d'y brancher la nappe.</li>
</ul>

<h2 class="page">3. Brancher, poste débranché du secteur</h2>
<figure class="a"><figcaption>A. L'Audio Kit d'abord, dos du poste posé sur la table</figcaption>
<p>Marquer d'un point de peinture le coin de la broche 1. Enficher la fiche ESP32 : fil rouge au coin, ergot vers le bord de la carte, les 14 broches couvertes.</p>
{kit()}<p class="m">Carte vue côté composants, antenne en haut, comme dans le poste.</p></figure>
<figure class="b"><figcaption>B. Le shield ensuite (J5)</figcaption>
<p>Enficher la fiche SHIELD : elle n'entre que dans un sens, ne pas forcer. Plier la nappe à 45° juste à côté de J5 pour la faire monter, et ranger la longueur en trop à plat entre les deux cartes, sous le niveau de l'antenne.</p>
{shield()}<p class="m">Vu par l'arrière du poste, borniers en bas.</p></figure>

<h2 class="page">4. Vérifier le sens sur l'Audio Kit</h2>
<figure>{cases()}</figure>

<h2>5. Contrôler avant de mettre sous tension</h2>
<table>
<tr><th>Mesure, nappe branchée aux deux bouts</th><th>Attendu</th><th>Sinon</th></tr>
<tr><td><b>Hors tension</b> : TP4 du shield ↔ soudure de la broche 1 <b>sous</b> l'Audio Kit (3V3 du coin)</td><td class="n">près de 0 Ω</td><td>fiche retournée ou décalée : ne pas allumer</td></tr>
<tr><td><b>Hors tension</b> : TP4 ↔ TP5</td><td>pas 0 Ω</td><td>court-circuit : chercher un fil écrasé</td></tr>
<tr><td><b>Sous tension</b> : TP4 ↔ TP5</td><td class="n">3,2 à 3,4 V</td><td>couper tout de suite</td></tr>
</table>
<p><b>Vérifier la masse ne suffit pas</b> : ses deux fils (2 et 13) s'échangent quand la fiche est retournée, et le contact reste bon. Seul le test du 3V3 montre l'erreur.</p>

<h2>Brochage, fil par fil</h2>
{pinout()}
</main></body></html>
"""

if __name__ == "__main__":
    OUT.write_text(HTML, encoding="utf-8")
    print(OUT)
    chrome = pathlib.Path("/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")
    if chrome.exists():
        pdf = OUT.with_suffix(".pdf")
        subprocess.run([str(chrome), "--headless=new", "--disable-gpu", "--no-pdf-header-footer", f"--print-to-pdf={pdf}", OUT.as_uri()],
                       check=True, capture_output=True, timeout=60)
        print(pdf)
