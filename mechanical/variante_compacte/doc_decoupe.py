# -*- coding: utf-8 -*-
"""
Dossier de découpe du teck (PDF à imprimer) pour la version basse du « Tuner 1975 ».

Lit le modèle radio_reveil_compact.FCStd, vérifie sur les profils des quatre planches que les cotes
dessinées sont celles du modèle, rend une vue éclatée du bois, puis écrit decoupe_teck.pdf (A4 paysage) :
débit, dessus, côtés, planche du bas (gabarit 1:1 et coupes), assemblage.

Usage, depuis la racine du dépôt :
    LANG=fr_FR.UTF-8 /Applications/FreeCAD.app/Contents/Resources/bin/python \
        mechanical/variante_compacte/doc_decoupe.py [--out <dossier>]
"""
import time
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.append('/Applications/FreeCAD.app/Contents/Resources/lib')

import FreeCAD as App  # noqa: E402

OUT = os.path.abspath(sys.argv[sys.argv.index('--out') + 1]) if '--out' in sys.argv else HERE
PREVIEW = '--png' in sys.argv          # aperçu PNG de chaque page, pour relecture
MODEL = os.path.join(HERE, 'radio_reveil_compact.FCStd')
WOOD = ('Dessus', 'Cote_G', 'Cote_D', 'Dessous')


# ---------------------------------------------------------------------------------------------
# Cotes lues dans le modèle, vérifiées sur les profils des planches
# ---------------------------------------------------------------------------------------------
def read_model(doc):
    ss = doc.getObject('Params')
    names = ('larg', 'prof', 'haut', 'Dw', 't_w', 't_b', 't_bs', 't_bh', 't_d', 'rec', 'rb', 'gap', 'r_top', 'foot_inset',
             'foot_d', 'foot_h', 'foot_screw', 'foot_seat', 'panel_screw', 'port_x', 'sg_av', 'sg_ar', 'sg_ev_w')
    p = {n: float(ss.get(n)) for n in names}
    W, H, D, t = p['larg'], p['haut'], p['Dw'], p['t_w']
    fr = p['rec'] + p['t_d']                      # profondeur des feuillures, et retrait de la planche du bas
    q = {
        'W': W, 'H': H, 'D': D, 't': t, 'H_in': H - t, 'W_in': W - 2 * t,
        'rb': p['rb'], 'fr': fr, 'r': p['r_top'],
        'bW': W - 2 * t, 'bD': D - 2 * fr, 'bT': p['t_b'] + p['t_bs'] + p['t_bh'], 'floor': p['t_b'] + p['t_bs'],
        'sg_av': p['sg_av'] - fr, 'sg_ar': (D - fr) - p['sg_ar'],
        'ev0': p['port_x'] - p['sg_ev_w'] / 2 - t, 'ev_w': p['sg_ev_w'],
        'foot': p['foot_inset'], 'foot_d': p['foot_d'], 'foot_in': p['foot_screw'] - p['foot_seat'],
        'screw': p['panel_screw'],
    }
    q['ev1'] = q['ev0'] + q['ev_w']
    # Vis des panneaux (X, Z), calculées comme dans la macro de base à partir de toute la feuille Params.
    import radio_reveil_tuner as base
    allp = {}
    for cell in ss.getUsedCells():
        alias = ss.getAlias(cell)
        if alias:
            try:
                allp[alias] = float(ss.get(alias))
            except (TypeError, ValueError):
                pass
    xz = base.panel_screws(allp)
    q['screw_x'] = sorted({round(x, 2) for x, _ in xz})
    q['screw_z'] = sorted({round(z, 2) for _, z in xz})
    q['depth'] = q['bT'] - q['floor']
    shapes = {n: doc.getObject(n).Shape for n in WOOD}

    def pts(shape, normal, d):
        out = set()
        for w in shape.slice(App.Vector(*normal), d):
            out |= {tuple(round(c, 2) for c in v.Point) for v in w.Vertexes}
        return out

    def near(a, b):
        return abs(a - b) < .02
    errors = []

    def check(ok, text):
        if not ok:
            errors.append(text)
    # Dessus : onglets 260,5 / 224,5, épaisseur 18, feuillures 3,6 x 7 traversantes.
    bb = shapes['Dessus'].BoundBox
    check(near(bb.ZLength, t) and near(bb.YLength, D), 'dessus : épaisseur ou largeur')
    prof = pts(shapes['Dessus'], (0, 1, 0), D / 2)
    check({(round(t, 2), round(D / 2, 2), round(H - t, 2)), (round(W - t, 2), round(D / 2, 2), round(H - t, 2))} <= prof, 'dessus : onglets')
    rab = pts(shapes['Dessus'], (0, 0, 1), H - t + q['rb'] / 2)
    check(any(near(y, fr) for _, y, _ in rab) and any(near(y, D - fr) for _, y, _ in rab), 'dessus : feuillures')
    check(not pts(shapes['Dessus'], (0, 0, 1), H - t + q['rb'] + .3) or
          not any(near(y, fr) for _, y, _ in pts(shapes['Dessus'], (0, 0, 1), H - t + q['rb'] + .3)), 'dessus : hauteur des feuillures')
    # Côtés : 129 / 111, feuillures 7 x 3,6 de bout en bout.
    for n, x_in, x_rb in (('Cote_G', t, t - q['rb']), ('Cote_D', W - t, W - t + q['rb'])):
        bb = shapes[n].BoundBox
        check(near(bb.XLength, t) and near(bb.ZMin, -p['t_bs']), n + ' : épaisseur ou pied')
        prof = pts(shapes[n], (0, 1, 0), D / 2)
        check((round(x_in, 2), round(D / 2, 2), round(H - t, 2)) in prof, n + ' : onglet')
        for z in (1, H / 2, H - t + 2):
            sec = pts(shapes[n], (0, 0, 1), z)
            check((round(x_rb, 2), round(fr, 2), round(z, 2)) in sec and (round(x_rb, 2), round(D - fr, 2), round(z, 2)) in sec, n + ' : feuillures à Z %g' % z)
    # Planche du bas : cotes, trois saignées et volume.
    bb = shapes['Dessous'].BoundBox
    check(near(bb.XLength, q['bW']) and near(bb.YLength, q['bD']) and near(bb.ZLength, q['bT']), 'dessous : cotes')
    x0, y0 = bb.XMin, bb.YMin
    solid = pts(shapes['Dessous'], (0, 0, 1), q['floor'] + q['depth'] / 2)
    want = {(round(x0 + q['ev0'], 2), round(y0 + q['sg_av'], 2)), (round(x0 + q['ev1'], 2), round(y0 + q['bD'] - q['sg_ar'], 2))}
    check(want <= {(x, y) for x, y, _ in solid}, 'dessous : saignées')
    full = q['bW'] * q['bD'] * q['bT']
    cut = q['depth'] * (q['bW'] * (q['sg_av'] + q['sg_ar']) + q['ev_w'] * (q['bD'] - q['sg_av'] - q['sg_ar']))
    check(abs(shapes['Dessous'].Volume - (full - cut)) < 1, 'dessous : volume (%.0f au lieu de %.0f)' % (shapes['Dessous'].Volume, full - cut))
    if errors:
        raise SystemExit('Cotes du dossier différentes du modèle : ' + ' ; '.join(errors))
    q['removed_cm3'] = cut / 1000
    return q


# ---------------------------------------------------------------------------------------------
# Vue éclatée du bois (FreeCAD, comme tools/cad.py)
# ---------------------------------------------------------------------------------------------
def render_exploded(shapes, path):
    """Vue éclatée des quatre planches. Les formes sont copiées dans un document vide : ouvrir le modèle complet
    en mode graphique maille aussi les panneaux JLCPCB, ce qui peut prendre des dizaines de minutes."""
    import FreeCADGui as Gui
    import locale
    from radio_lib import WOOD_COLOR
    locale.setlocale(locale.LC_NUMERIC, 'C')
    Gui.showMainWindow()
    doc = App.newDocument('Eclate')
    moves = {'Dessus': (0, 0, 110), 'Cote_G': (-75, 0, 0), 'Cote_D': (75, 0, 0), 'Dessous': (0, -95, -45)}
    for n in WOOD:
        o = doc.addObject('Part::Feature', n)
        s = shapes[n].copy()
        s.translate(App.Vector(*moves[n]))
        o.Shape = s
    doc.recompute()
    for o in doc.Objects:
        o.ViewObject.ShapeColor = WOOD_COLOR
        o.ViewObject.LineWidth = 1.5
        o.ViewObject.Deviation = 0.05
    view = Gui.activeDocument().activeView()
    view.setCameraType('Orthographic')
    Gui.getMainWindow().resize(1600, 1000)
    Gui.updateGui()
    rot = App.Rotation(App.Vector(1, 0, 0), App.Vector(0, 0, 1), App.Vector(1.0, -2.2, 0.95), 'ZYX')
    view.setCameraOrientation(rot.Q)
    view.fitAll()
    Gui.updateGui()
    view.saveImage(path, 2400, 1500, 'White')
    App.closeDocument(doc.Name)


# ---------------------------------------------------------------------------------------------
# Dessin : une page A4 paysage en millimètres papier
# ---------------------------------------------------------------------------------------------
import matplotlib  # noqa: E402
matplotlib.use('Agg')
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.backends.backend_pdf import PdfPages  # noqa: E402
from matplotlib.patches import Polygon, Circle, Arc  # noqa: E402

PW, PH, M = 297.0, 210.0, 10.0
INK, GREY, HATCH = '#111111', '#777777', '#555555'
LW, THIN = 0.7, 0.3
TITLE = 'Tuner 1975 — version basse — boîtier en teck de 18 mm'


def fmt(v):
    s = ('%.2f' % v).rstrip('0').rstrip('.')
    return s.replace('.', ',')


class Page:
    def __init__(self, pdf, number, total, heading, scale_note):
        self.pdf, self.number = pdf, number
        self.fig = plt.figure(figsize=(PW / 25.4, PH / 25.4))
        ax = self.fig.add_axes([0, 0, 1, 1])
        ax.set_xlim(0, PW)
        ax.set_ylim(0, PH)
        ax.set_aspect('equal')
        ax.axis('off')
        self.ax = ax
        # Cadre et cartouche
        ax.add_patch(plt.Rectangle((M, M), PW - 2 * M, PH - 2 * M, fill=False, lw=0.8, ec=INK))
        ax.plot([M, PW - M], [M + 12, M + 12], color=INK, lw=0.5)
        ax.text(M + 3, M + 6, heading, fontsize=11, weight='bold', va='center', color=INK)
        ax.text(150, M + 8.2, TITLE + ' — cotes en mm, modèle du %s' % time.strftime('%d/%m/%Y'), fontsize=6.3, va='center', color=INK)
        ax.text(150, M + 3.8, scale_note, fontsize=6.3, va='center', color=INK, weight='bold')
        ax.text(PW - M - 3, M + 6, '%d / %d' % (number, total), fontsize=9, ha='right', va='center', color=INK)

    # -- primitives
    def poly(self, pts, lw=LW, fill='none', hatch=None, ls='-', ec=INK, z=2):
        self.ax.add_patch(Polygon(pts, closed=True, fill=fill != 'none', fc=fill if fill != 'none' else 'none', ec=ec, lw=lw,
                                  hatch=hatch, ls=ls, zorder=z))

    def line(self, pts, lw=LW, ls='-', color=INK, z=3):
        xs, ys = zip(*pts)
        self.ax.plot(xs, ys, color=color, lw=lw, ls=ls, zorder=z, solid_capstyle='butt')

    def text(self, x, y, s, size=7.5, ha='center', va='center', rot=0, weight='normal', color=INK, bg=False):
        box = dict(fc='white', ec='none', pad=0.8) if bg else None
        self.ax.text(x, y, s, fontsize=size, ha=ha, va=va, rotation=rot, weight=weight, color=color, zorder=6,
                     linespacing=1.35, bbox=box)

    def block(self, x, y, lines, size=7.5, gap=4.3, bullet=False, weight=None):
        """Paragraphes alignés à gauche, de haut en bas à partir de y. Renvoie le y suivant."""
        for item in lines:
            if item is None:
                y -= gap * 0.6
                continue
            w = 'normal'
            if isinstance(item, tuple):
                item, w = item
            for k, chunk in enumerate(item.split('\n')):
                pre = ('•  ' if k == 0 else '    ') if bullet and w == 'normal' else ''
                self.text(x, y, pre + chunk, size=size, ha='left', va='top', weight=weight or w)
                y -= gap
        return y

    def arrow_head(self, x, y, dx, dy, size=2.0):
        import math
        n = math.hypot(dx, dy)
        ux, uy = dx / n, dy / n
        px, py = -uy, ux
        a = (x, y)
        b = (x - ux * size + px * size * 0.32, y - uy * size + py * size * 0.32)
        c = (x - ux * size - px * size * 0.32, y - uy * size - py * size * 0.32)
        self.ax.add_patch(Polygon([a, b, c], closed=True, fc=INK, ec=INK, lw=0.2, zorder=5))

    def dim(self, a, b, off, label=None, side=1, size=7, ext_from=None):
        """Cote entre les points papier a et b, décalée de off perpendiculairement (côté side)."""
        import math
        (x1, y1), (x2, y2) = a, b
        dx, dy = x2 - x1, y2 - y1
        n = math.hypot(dx, dy)
        ux, uy = dx / n, dy / n
        px, py = -uy * side, ux * side
        o1 = (x1 + px * off, y1 + py * off)
        o2 = (x2 + px * off, y2 + py * off)
        for (sx, sy), (ox, oy) in (((x1, y1), o1), ((x2, y2), o2)):
            self.line([(sx + px * 1.0, sy + py * 1.0), (ox + px * 1.5, oy + py * 1.5)], lw=THIN, color=INK)
        self.line([o1, o2], lw=THIN)
        self.arrow_head(o2[0], o2[1], ux, uy)
        self.arrow_head(o1[0], o1[1], -ux, -uy)
        ang = math.degrees(math.atan2(uy, ux))
        if ang > 90.1 or ang < -89.9:
            ang += 180
        label = label if label is not None else fmt(n / self.k)
        tx, ty = (o1[0] + o2[0]) / 2 + px * 2.2, (o1[1] + o2[1]) / 2 + py * 2.2
        if n < 9:                                          # cote courte : texte à côté
            tx, ty = o2[0] + ux * 2 + px * 2.2, o2[1] + uy * 2 + py * 2.2
            self.text(tx, ty, label, size=size, rot=ang, ha='left' if abs(ux) > .5 else 'center')
            return
        self.text(tx, ty, label, size=size, rot=ang)

    def leader(self, a, b, label, size=7, ha='left'):
        self.line([a, b], lw=THIN)
        self.ax.add_patch(Circle(a, 0.5, fc=INK, ec=INK, zorder=5))
        self.text(b[0] + (1.2 if ha == 'left' else -1.2), b[1], label, size=size, ha=ha)

    # -- repère d'une vue : modèle (mm) -> papier
    def view(self, ox, oy, k, title=None, title_dy=None):
        self.ox, self.oy, self.k = ox, oy, k
        if title:
            self.text(ox, oy + (title_dy if title_dy is not None else 0), title, size=8.5, ha='left', va='bottom', weight='bold')
        return self

    def P(self, x, y):
        return (self.ox + self.k * x, self.oy + self.k * y)

    def Ps(self, pts):
        return [self.P(x, y) for x, y in pts]

    def scale_bar(self, x, y, length=100):
        self.line([(x, y), (x + length, y)], lw=0.8)
        for i in range(0, length + 1, 10):
            h = 2.5 if i % 50 == 0 else 1.5
            self.line([(x + i, y), (x + i, y + h)], lw=0.4)
        self.text(x + length / 2, y - 3, 'contrôle d\'impression : ce trait doit mesurer %d mm' % length, size=7)

    def save(self):
        self.pdf.savefig(self.fig)
        if PREVIEW:
            self.fig.savefig(os.path.join(OUT, 'decoupe_teck_page%d.png' % self.number), dpi=130)
        plt.close(self.fig)


def hatched(pg, pts):
    pg.poly(pg.Ps(pts), lw=THIN, fill='#ececec', hatch='////', ec=HATCH, z=1)


def crop(img):
    import matplotlib.image as mpimg
    import numpy as np
    im = mpimg.imread(img)
    mask = (im[..., :3] < 0.97).any(axis=2)
    ys, xs = np.where(mask)
    if len(xs):
        pad = 20
        im = im[max(0, ys.min() - pad):ys.max() + pad, max(0, xs.min() - pad):xs.max() + pad]
    return im


# ---------------------------------------------------------------------------------------------
# Pages
# ---------------------------------------------------------------------------------------------
def page_debit(pdf, q, n, total, img):
    pg = Page(pdf, n, total, 'Débit du teck', 'Plans cotés aux pages 2 à 5 ; montage page 6.')
    pg.text(M + 3, PH - M - 6, 'Pièces à débiter dans la planche de teck de 18 mm', size=12, ha='left', weight='bold')
    rows = [('Pièce', 'Qté', 'Longueur', 'Largeur', 'Ép.', 'Coupes et usinages'),
            ('Dessus', '1', '%s à la pointe' % fmt(q['W']), fmt(q['D']), fmt(q['t']),
             'onglets à 45° aux deux bouts (%s à l\'intérieur) ;\nfeuillures %s × %s dessous, avant et arrière' % (fmt(q['W_in']), fmt(q['rb']), fmt(q['fr']))),
            ('Côtés', '2', '%s à la pointe' % fmt(q['H']), fmt(q['D']), fmt(q['t']),
             'onglet à 45° en haut (%s à l\'intérieur), équerre en bas ;\nfeuillures %s × %s face intérieure, avant et arrière' % (fmt(q['H_in']), fmt(q['rb']), fmt(q['fr']))),
            ('Planche du bas', '1', fmt(q['bW']), fmt(q['bD']), fmt(q['bT']),
             'équerre ; trois saignées de %s mm de profondeur\n(%s cm³ enlevés), avant-trous des pieds' % (fmt(q['depth']), fmt(round(q['removed_cm3'])))),
            ]
    cols = [M + 3, M + 30, M + 39, M + 64, M + 78, M + 88]
    y = PH - M - 16
    for i, r in enumerate(rows):
        for c, s in zip(cols, r):
            pg.text(c, y, s, size=7, ha='left', va='top', weight='bold' if i == 0 else 'normal')
        y -= 5.5 if i == 0 else 10.5
        pg.line([(M + 3, y + 2.2), (M + 168, y + 2.2)], lw=THIN, color=GREY)
    y = pg.block(M + 3, y - 3, [
        ('Planche nécessaire', 'bold'),
        'Largeur : %s mm finis, 125 mm brut au moins. Fil du bois dans la longueur de chaque pièce :' % fmt(q['D']),
        'horizontal sur le dessus et la planche du bas, vertical sur les côtés.',
        None,
        ('Ordre conseillé', 'bold'),
        '1. Dégauchir, raboter à 18 mm, délignier à %s (U) et %s (planche du bas).' % (fmt(q['D']), fmt(q['bD'])),
        '2. Couper les onglets du dessus et des côtés, puis la planche du bas d\'équerre à %s.' % fmt(q['bW']),
        '3. Feuillures du dessus et des côtés, traversantes (pages 2 et 3).',
        '4. Saignées de la planche du bas (pages 4 et 5) : les deux dans la longueur, puis celle de l\'évent.',
        '5. Montage à blanc avec la façade et le dos, puis collage et finitions (page 6).',
        None,
        ('Fil continu autour du U (conseillé)', 'bold'),
        'Débiter côté gauche, dessus et côté droit l\'un après l\'autre, face extérieure vers le haut. À chaque angle (V),',
        'deux coupes à 45° se rejoignent sur la face extérieure : il ne s\'y perd qu\'un trait de scie et le fil fait le tour.',
    ], size=7.3, gap=4.1)
    y_text = y
    # Vue éclatée
    im = crop(img)
    h, w = im.shape[:2]
    bw = 100.0
    bh = bw * h / w
    x0, y0 = PW - M - bw - 2, PH - M - 4 - bh
    pg.ax.imshow(im, extent=(x0, x0 + bw, y0, y0 + bh), zorder=1, interpolation='lanczos')
    pg.text(x0 + bw / 2, y0 - 2, 'Vue éclatée du bois, côté façade', size=7)
    # Plan de débit : le U d'un seul tenant (fil continu), puis la planche du bas.
    k = 1 / 3.0
    kerf = 4.0
    L_u = q['H'] + q['W'] + q['H'] + 2 * kerf + 2 * 15
    L = L_u + kerf + q['bW'] + 15
    pg.view((PW - L * k) / 2, M + 20, k, 'Plan de débit conseillé — échelle 1:3 — planche d\'environ %d mm de long, %s mm de large finis'
            % (round(L / 10) * 10, fmt(q['D'])), title_dy=(q['D'] + 4) * k + 9)
    assert y_text > M + 20 + (q['D'] + 4) * k + 16, 'page 1 : texte sur le plan de débit'
    D = q['D']
    pg.poly(pg.Ps([(0, 0), (L, 0), (L, D + 4), (0, D + 4)]), lw=THIN, ec=GREY, fill='#faf7f1')
    x = 15.0
    pieces = [('côté gauche', q['H']), ('dessus', q['W']), ('côté droit', q['H'])]
    for i, (name, length) in enumerate(pieces):
        pg.poly(pg.Ps([(x, 2), (x + length, 2), (x + length, D + 2), (x, D + 2)]), lw=LW, fill='#efe3cf')
        pg.text(*pg.P(x + length / 2, D / 2 + 8), name, size=7.5, weight='bold')
        pg.text(*pg.P(x + length / 2, D / 2 - 6), '%s à la pointe' % fmt(length), size=6.8)
        if i < 2:                                           # coupe en V : deux traits à 45° qui se rejoignent sur la face vue
            xm = x + length + kerf / 2
            pg.line(pg.Ps([(xm, 2), (xm, D + 2)]), lw=0.9, ls=(0, (3, 1.5)))
            pg.text(*pg.P(xm, D + 8), 'V', size=7, weight='bold')
        x += length + kerf
    x += 15 - kerf
    pg.line(pg.Ps([(x, 0), (x, D + 4)]), lw=0.5, ls=(0, (1, 1.5)), color=GREY)
    x += kerf
    pg.poly(pg.Ps([(x, 2 + D - q['bD']), (x + q['bW'], 2 + D - q['bD']), (x + q['bW'], D + 2), (x, D + 2)]), lw=LW, fill='#efe3cf')
    pg.text(*pg.P(x + q['bW'] / 2, D / 2 + 8), 'planche du bas', size=7.5, weight='bold')
    pg.text(*pg.P(x + q['bW'] / 2, D / 2 - 6), '%s × %s' % (fmt(q['bW']), fmt(q['bD'])), size=6.8)
    pg.line(pg.Ps([(20, -6), (L - 20, -6)]), lw=0.4, color=GREY)
    pg.arrow_head(*pg.P(L - 20, -6), 1, 0)
    pg.text(*pg.P(L / 2, -14), 'sens du fil', size=6.5, color=GREY)
    pg.save()


def page_dessus(pdf, q, n, total):
    pg = Page(pdf, n, total, 'Dessus — 1 pièce', 'Échelle indiquée par vue ; ne pas mesurer sur le papier.')
    t, W, D, rb, fr, r = q['t'], q['W'], q['D'], q['rb'], q['fr'], q['r']
    # Vue 1 : profil (coupe au milieu de la profondeur), 1:1, face extérieure en haut.
    pg.view(M + 13, PH - M - 46, 1.0, 'Profil, coupe au milieu de la profondeur — échelle 1:1', title_dy=t + 13)
    prof = [(0, t), (W, t), (W - t, 0), (t, 0)]
    pg.poly(pg.Ps(prof), fill='#f4efe6')
    for cx, t1, t2 in ((r, 90, 135), (W - r, 45, 90)):     # arrondi R8 après collage, en trait mixte
        pg.ax.add_patch(Arc(pg.P(cx, t - r), 2 * r, 2 * r, theta1=t1, theta2=t2, lw=0.6, ls=(0, (4, 1.5, 1, 1.5)), color=INK, zorder=4))
    pg.dim(pg.P(0, t), pg.P(W, t), 7, side=1)
    pg.dim(pg.P(t, 0), pg.P(W - t, 0), 7, side=-1)
    pg.dim(pg.P(W, 0), pg.P(W, t), 6, side=-1)
    pg.text(*pg.P(t + 5, 3), '45°', size=7, ha='left')
    pg.text(*pg.P(W - t - 5, 3), '45°', size=7, ha='right')
    pg.text(*pg.P(W / 2, t / 2), 'face extérieure en haut', size=6.5, color=GREY)
    pg.leader(pg.P(2.5, t - 2.5), pg.P(-2, -12), 'R%s après collage' % fmt(r), size=6.5)
    # Vue 2 : coupe A-A en travers, 1:1.
    pg.view(M + 13, M + 34, 1.0, 'Coupe A-A, en travers — échelle 1:1', title_dy=t + 13)
    sec = [(0, rb), (0, t), (D, t), (D, rb), (D - fr, rb), (D - fr, 0), (fr, 0), (fr, rb)]
    pg.poly(pg.Ps(sec), fill='#f4efe6')
    pg.dim(pg.P(0, t), pg.P(D, t), 7)
    pg.dim(pg.P(fr, 0), pg.P(D - fr, 0), 7, side=-1)
    pg.dim(pg.P(0, rb), pg.P(fr, rb), 5, side=-1, label=fmt(fr))
    pg.dim(pg.P(0, rb), pg.P(0, t), 5, side=1, label=fmt(t - rb))
    pg.dim(pg.P(fr, 0), pg.P(fr, rb), 4, side=1, label=fmt(rb))
    pg.text(*pg.P(D / 2, t / 2 + 1), 'avant ← → arrière (symétrique)', size=6.5, color=GREY)
    # Vue 3 : vue de dessous, 1:2.
    k = 0.5
    pg.view(PW - M - 12 - W * k, M + 30, k, 'Vue de dessous — échelle 1:2', title_dy=D * k + 13)
    pg.poly(pg.Ps([(0, 0), (W, 0), (W, D), (0, D)]))
    for x in (t, W - t):
        pg.line(pg.Ps([(x, fr), (x, D - fr)]), lw=LW)
    for y in (fr, D - fr):
        pg.line(pg.Ps([(t - rb, y), (W - t + rb, y)]), lw=LW)
    for x in (t - rb, W - t + rb):
        pg.line(pg.Ps([(x, 0), (x, fr)]), lw=THIN)
        pg.line(pg.Ps([(x, D - fr), (x, D)]), lw=THIN)
    hatched(pg, [(t, 0), (W - t, 0), (W - t, fr), (t, fr)])
    hatched(pg, [(t, D - fr), (W - t, D - fr), (W - t, D), (t, D)])
    pg.text(*pg.P(W / 2, D / 2 + 7), 'face de dessous (intérieur du boîtier) :', size=6.5, color=GREY)
    pg.text(*pg.P(W / 2, D / 2), '%s × %s entre les onglets et les feuillures' % (fmt(q['W_in']), fmt(D - 2 * fr)), size=6.5, color=GREY)
    pg.text(*pg.P(W / 2, D / 2 - 9), 'avant en bas de la vue', size=6.5, color=GREY)
    pg.text(*pg.P(t / 2, D / 2), 'onglet', size=6, rot=90, color=GREY)
    pg.text(*pg.P(W - t / 2, D / 2), 'onglet', size=6, rot=90, color=GREY)
    pg.dim(pg.P(0, D), pg.P(W, D), 7)
    pg.dim(pg.P(t, 0), pg.P(W - t, 0), 7, side=-1)
    pg.dim(pg.P(W, 0), pg.P(W, D), 7, side=-1)
    pg.text(*pg.P(W / 2, -26), 'hachures : feuillures de %s de large et %s de haut, débouchantes dans les onglets' % (fmt(fr), fmt(rb)), size=6.5)
    # Notes, à gauche entre le profil et la coupe.
    pg.block(M + 3, PH - M - 82, [
        ('Usinage', 'bold'),
        'Onglets à 45° sur toute la largeur de %s mm, pointe sur la face extérieure.' % fmt(D),
        'Feuillures avant et arrière sur la face de dessous : %s mm de haut, %s mm de' % (fmt(rb), fmt(fr)),
        'profondeur depuis la face avant (et arrière), de bout en bout : elles débouchent',
        'dans les onglets. Le panneau de 1,6 mm s\'y loge avec 0,5 mm de jeu en haut.',
        None,
        ('Vis du panneau dans le dessus (au montage)', 'bold'),
        'Milieu : à %s mm du bout gauche, à %s mm sous la face de dessus.' % (fmt(q['screw_x'][1]), fmt(q['H'] - q['screw_z'][1])),
        'Coins : dans le plan de l\'onglet. Percer à travers les trous du panneau.',
    ], size=7, gap=3.9)
    pg.save()


def page_cotes(pdf, q, n, total):
    pg = Page(pdf, n, total, 'Côtés — 2 pièces identiques', 'Échelle 1:1 ; ne pas mesurer sur le papier.')
    t, H, D, rb, fr, r = q['t'], q['H'], q['D'], q['rb'], q['fr'], q['r']
    # Profil (côté gauche vu de face), 1:1.
    pg.view(M + 42, M + 36, 1.0, 'Profil, coupe au milieu de la profondeur — 1:1', title_dy=H + 14)
    prof = [(0, 0), (0, H), (t, H - t), (t, 0)]
    pg.poly(pg.Ps(prof), fill='#f4efe6')
    pg.ax.add_patch(Arc(pg.P(r, H - r), 2 * r, 2 * r, theta1=90, theta2=180, lw=0.6, ls=(0, (4, 1.5, 1, 1.5)), color=INK, zorder=4))
    pg.dim(pg.P(0, 0), pg.P(0, H), 9, side=1)
    pg.dim(pg.P(t, 0), pg.P(t, H - t), 9, side=-1)
    pg.dim(pg.P(0, 0), pg.P(t, 0), 6, side=-1)
    pg.text(*pg.P(t + 3, H - t + 3), '45°', size=7, ha='left')
    pg.text(*pg.P(-20, H / 2), 'face extérieure', size=6.5, rot=90, color=GREY)
    pg.text(*pg.P(t + 21, H / 2), 'face intérieure (feuillures)', size=6.5, rot=90, color=GREY)
    pg.text(*pg.P(t / 2, -13), 'bas d\'équerre', size=6.5, color=GREY)
    pg.leader(pg.P(2.5, H - 2.5), pg.P(26, H + 6), 'R%s après collage' % fmt(r), size=6.5)
    # Coupe B-B horizontale, 1:1, profondeur à l'horizontale.
    pg.view(M + 118, M + 132, 1.0, 'Coupe B-B, horizontale — 1:1', title_dy=t + 16)
    sec = [(0, 0), (D, 0), (D, t - rb), (D - fr, t - rb), (D - fr, t), (fr, t), (fr, t - rb), (0, t - rb)]
    pg.poly(pg.Ps(sec), fill='#f4efe6')
    pg.dim(pg.P(0, 0), pg.P(D, 0), 7, side=-1)
    pg.dim(pg.P(fr, t), pg.P(D - fr, t), 7)
    pg.dim(pg.P(0, t - rb), pg.P(fr, t - rb), 5, side=1, label=fmt(fr))
    pg.dim(pg.P(0, 0), pg.P(0, t - rb), 6, side=1, label=fmt(t - rb))
    pg.dim(pg.P(D, t - rb), pg.P(D, t), 6, side=-1, label=fmt(rb))
    pg.text(*pg.P(D / 2, (t - rb) / 2), 'face extérieure en bas (bois vu : %s mm)' % fmt(t - rb), size=6.5, color=GREY)
    pg.text(*pg.P(D / 2, t - rb / 2), 'face intérieure', size=6.5, color=GREY)
    pg.text(*pg.P(-14, t / 2), 'avant', size=6.5, rot=90, color=GREY)
    pg.text(*pg.P(D + 15, t / 2), 'arrière', size=6.5, rot=90, color=GREY)
    pg.block(M + 118, M + 104, [
        ('Usinage', 'bold'),
        'Onglet à 45° en haut, sur toute la largeur de %s mm, pointe sur la face' % fmt(D),
        'extérieure ; bas d\'équerre.',
        'Feuillures avant et arrière sur la face intérieure : %s mm dans l\'épaisseur,' % fmt(rb),
        '%s mm de profondeur depuis la face avant (et arrière), du bas jusqu\'à' % fmt(fr),
        'l\'onglet, où elles débouchent.',
        'Les deux côtés sont identiques : on retourne la pièce pour le côté droit.',
        None,
        ('Vis des panneaux dans les côtés (au montage)', 'bold'),
        'Coins du bas : à %s mm du bas, au milieu de l\'épaulement de %s mm' % (fmt(q['screw_z'][0]), fmt(rb)),
        '(à %s mm de la face intérieure).' % fmt(q['t'] - q['screw_x'][0]),
        'Coins du haut : dans le plan de l\'onglet. Percer à travers les trous',
        'du panneau, après collage.',
    ], size=7, gap=3.9)
    pg.save()


def page_bas_gabarit(pdf, q, n, total):
    pg = Page(pdf, n, total, 'Planche du bas — gabarit', 'GABARIT 1:1 : imprimer à 100 %, sans « ajuster à la page ».')
    bW, bD, t = q['bW'], q['bD'], q['bT']
    ox = (PW - bW) / 2 + 8
    pg.view(ox, M + 44, 1.0, 'Vue de dessus, chant avant en bas — échelle 1:1', title_dy=bD + 22)
    pg.poly(pg.Ps([(0, 0), (bW, 0), (bW, bD), (0, bD)]), lw=0.9)
    av, ar, e0, e1 = q['sg_av'], q['sg_ar'], q['ev0'], q['ev1']
    hatched(pg, [(0, 0), (bW, 0), (bW, av), (0, av)])
    hatched(pg, [(0, bD - ar), (bW, bD - ar), (bW, bD), (0, bD)])
    hatched(pg, [(e0, av), (e1, av), (e1, bD - ar), (e0, bD - ar)])
    pg.text(*pg.P(bW * 0.6, av / 2), 'saignée avant : %s de large, %s de profondeur' % (fmt(av), fmt(q['depth'])), size=7, weight='bold', bg=True)
    pg.text(*pg.P(bW * 0.6, bD - ar / 2), 'saignée arrière : %s de large, %s de profondeur' % (fmt(ar), fmt(q['depth'])), size=7, weight='bold', bg=True)
    pg.text(*pg.P((e0 + e1) / 2, (av + bD - ar) / 2), 'saignée de l\'évent : %s de large, %s de profondeur' % (fmt(q['ev_w']), fmt(q['depth'])),
            size=6.8, weight='bold', rot=90, bg=True)
    pg.text(*pg.P(e0 / 2, (av + bD - ar) / 2), 'pleine épaisseur\n%s' % fmt(t), size=7, color=GREY)
    pg.text(*pg.P((e1 + bW) / 2, (av + bD - ar) / 2), 'pleine épaisseur %s' % fmt(t), size=7, color=GREY)
    # Pieds (dessous) en pointillés
    f, fd = q['foot'], q['foot_d']
    for x in (f, bW - f):
        for y in (f, bD - f):
            pg.ax.add_patch(Circle(pg.P(x, y), fd / 2, fill=False, ls=(0, (2, 1.5)), lw=0.5, ec=INK, zorder=4))
            pg.line([pg.P(x - 2, y), pg.P(x + 2, y)], lw=0.3)
            pg.line([pg.P(x, y - 2), pg.P(x, y + 2)], lw=0.3)
    # Cotes
    pg.dim(pg.P(0, bD), pg.P(bW, bD), 14)
    pg.dim(pg.P(0, bD), pg.P(e0, bD), 7, label=fmt(e0))
    pg.dim(pg.P(e0, bD), pg.P(e1, bD), 7, label=fmt(q['ev_w']))
    pg.dim(pg.P(e1, bD), pg.P(bW, bD), 7, label=fmt(bW - e1))
    pg.dim(pg.P(0, 0), pg.P(0, bD), 16, side=1)
    pg.dim(pg.P(0, 0), pg.P(0, av), 8, side=1, label=fmt(av))
    pg.dim(pg.P(0, bD - ar), pg.P(0, bD), 8, side=1, label=fmt(ar))
    pg.dim(pg.P(bW, 0), pg.P(bW, f), 7, side=-1, label=fmt(f))
    pg.dim(pg.P(bW - f, 0), pg.P(bW, 0), 7, side=-1, label=fmt(f))
    pg.text(*pg.P(bW / 2, -6), 'CHANT AVANT (contre la façade)', size=7, weight='bold')
    pg.text(*pg.P(-24, bD / 2), 'bout gauche (vu de face)', size=6.5, rot=90, color=GREY)
    pg.scale_bar(M + 6, M + 20)
    pg.text(PW - M - 4, M + 17, 'Cercles en pointillés : pieds Ø%s sous la planche, axes à %s mm des bords' % (fmt(fd), fmt(f)), size=6.5, ha='right', color=GREY)
    pg.save()


def page_bas_coupes(pdf, q, n, total):
    pg = Page(pdf, n, total, 'Planche du bas — coupes et usinage', 'Échelle 1:1 ; ne pas mesurer sur le papier.')
    bW, bD, t, d, fl = q['bW'], q['bD'], q['bT'], q['depth'], q['floor']
    av, ar, e0, e1 = q['sg_av'], q['sg_ar'], q['ev0'], q['ev1']
    # Coupe C-C en travers (dans la partie pleine), 1:1.
    pg.view(M + 22, PH - M - 52, 1.0, 'Coupe C-C, en travers, chant avant à gauche — 1:1', title_dy=t + 22)
    sec = [(0, 0), (bD, 0), (bD, fl), (bD - ar, fl), (bD - ar, t), (av, t), (av, fl), (0, fl)]
    pg.poly(pg.Ps(sec), fill='#f4efe6')
    pg.dim(pg.P(0, 0), pg.P(bD, 0), 7, side=-1)
    pg.dim(pg.P(0, t), pg.P(av, t), 7, label=fmt(av))
    pg.dim(pg.P(bD - ar, t), pg.P(bD, t), 7, label=fmt(ar))
    pg.dim(pg.P(0, 0), pg.P(0, fl), 6, side=1, label=fmt(fl))
    pg.dim(pg.P(bD - ar, fl), pg.P(bD - ar, t), 4, side=1, label=fmt(d))
    pg.dim(pg.P(bD, 0), pg.P(bD, t), 6, side=-1, label=fmt(t))
    pg.text(*pg.P(0, t + 15), 'avant', size=6.5, color=GREY, ha='left')
    pg.text(*pg.P(bD, t + 15), 'arrière', size=6.5, color=GREY, ha='right')
    # Coupe D-D en long, 1:1.
    pg.view(M + 22, M + 52, 1.0, 'Coupe D-D, en long, vue de face (avant vers soi) — 1:1', title_dy=t + 22)
    sec = [(0, 0), (bW, 0), (bW, t), (e1, t), (e1, fl), (e0, fl), (e0, t), (0, t)]
    pg.poly(pg.Ps(sec), fill='#f4efe6')
    pg.dim(pg.P(0, 0), pg.P(bW, 0), 7, side=-1)
    pg.dim(pg.P(0, t), pg.P(e0, t), 7, label=fmt(e0))
    pg.dim(pg.P(e0, t), pg.P(e1, t), 7, label=fmt(q['ev_w']))
    pg.dim(pg.P(e1, t), pg.P(bW, t), 7, label=fmt(bW - e1))
    pg.dim(pg.P(e1, fl), pg.P(e1, t), 4, side=-1, label=fmt(d))
    # trou de la vis du milieu du bas des panneaux, dans le chant (vue de face)
    sx, sz = q['screw_x'][1] - q['t'], q['screw_z'][0]
    pg.ax.add_patch(Circle(pg.P(sx, sz), 1.25, fill=False, lw=0.6, ec=INK, zorder=5))
    pg.leader(pg.P(sx + 1, sz), pg.P(sx + 25, -14), 'avant-trou Ø2,5 × 11 dans le chant, à %s du bout gauche et %s du dessous' % (fmt(sx), fmt(sz)), size=6.5)
    pg.text(*pg.P(sx + 26.2, -18.5), 'vis du milieu du bas de la façade ; même chose au dos. Percer à travers le panneau.', size=6.5, ha='left')
    pg.block(M + 165, PH - M - 18, [
        ('Usinage des saignées', 'bold'),
        'Profondeur %s mm exactement (+0,2 / −0) : il reste' % fmt(d),
        '%s mm de bois. Au plus près, une pièce passe à 0,75 mm' % fmt(fl),
        'au-dessus du fond : ne pas couper moins profond.',
        None,
        'Avant et arrière : dans la longueur, le long du fil,',
        'ouvertes sur le chant. Scie sur table en plusieurs passes',
        'ou défonceuse avec guide parallèle.',
        'Évent : en travers du fil, d\'une saignée à l\'autre,',
        'après elles : les éclats de sortie tombent dedans.',
        None,
        ('Pieds', 'bold'),
        'Quatre pieds Ø%s, axes à %s mm des bords, dessous.' % (fmt(q['foot_d']), fmt(q['foot'])),
        'Vis 3 × 10 : environ %s mm dans le bois.' % fmt(q['foot_in']),
        'Avant-trous Ø2,5 × 8. Mesurer ce qui dépasse du',
        'pied avant de visser.',
        None,
        ('Assemblage aux côtés', 'bold'),
        'Bout à bout entre les côtés, dessous à fleur de leur bas.',
        'Renforts non modélisés : Domino ou tourillons Ø8 dans',
        'les deux blocs pleins de 18 mm, à 20 mm au moins des',
        'chants.',
    ], size=7, gap=3.9)
    pg.save()


def page_montage(pdf, q, n, total):
    pg = Page(pdf, n, total, 'Montage, collage et finitions', 'Vis et avant-trous percés au montage, à travers les panneaux.')
    y = pg.block(M + 3, PH - M - 6, [
        ('Avant de coller', 'bold'),
        '1. Montage à blanc : U, planche du bas, façade et dos dans leurs feuillures. Le panneau doit entrer sans forcer,',
        '    avec 0,5 mm de jeu autour ; la planche du bas doit être à fleur du bas des côtés.',
        '2. Vérifier les saignées avec les pièces montées sur le dos et la façade : carte Discovery, ampli, convertisseur,',
        '    embase C8 et tube de l\'évent ne doivent toucher nulle part.',
        '3. Le teck est gras : dégraisser à l\'acétone les faces à coller (onglets, bouts de la planche du bas) juste',
        '    avant l\'encollage, sinon la colle tient mal.',
        None,
        ('Collage', 'bold'),
        '4. Onglets : la colle seule tient mal sur du bois de bout à 45°. Lamelles ou Domino dans chaque onglet, loin',
        '    des feuillures et des vis de coin, qui tombent dans le plan de l\'onglet.',
        '5. Planche du bas entre les côtés : Domino ou tourillons Ø8 dans les blocs pleins de 18 mm, à 20 mm au moins',
        '    des chants.',
        '6. Serrer à l\'équerre, contrôler les diagonales, laisser sécher complètement.',
        None,
        ('Après collage', 'bold'),
        '7. Arrondi R%s des deux arêtes du haut, à la défonceuse (fraise quart-de-rond R%s), à cheval sur les onglets.' % (fmt(q['r']), fmt(q['r'])),
        '8. Avant-trous des panneaux : Ø2,5, 11 mm de profondeur, percés à travers les trous des panneaux posés.',
        '    Diamètre à valider sur une chute avec les vis reçues ; cirer les vis, serrer modérément aux coins du haut.',
        '9. Pieds : quatre, à %s mm des bords de la planche du bas, avant-trous Ø2,5 × 8.' % fmt(q['foot']),
        '10. Ponçage et finition. Le rendu du dossier suppose un teck huilé.',
    ], size=7.3, gap=4.1)
    # Tableau des vis des panneaux
    xs, zs = q['screw_x'], q['screw_z']
    if len(xs) != 3 or len(zs) != 2:
        raise SystemExit('Vis des panneaux : 3 X et 2 Z attendus, %s / %s trouvés' % (xs, zs))
    corners, mid = '%s et %s' % (fmt(xs[0]), fmt(xs[2])), fmt(xs[1])
    rows = [('Vis de chaque panneau, Ø3 × %s' % fmt(q['screw']), 'X', 'Z', 'Entre dans'),
            ('Coins du haut', corners, fmt(zs[1]), 'dessus et côté (onglet)'),
            ('Milieu du haut', mid, fmt(zs[1]), 'dessus'),
            ('Coins du bas', corners, fmt(zs[0]), 'côtés'),
            ('Milieu du bas', mid, fmt(zs[0]), 'chant de la planche du bas')]
    cols = [M + 3, M + 52, M + 74, M + 88]
    y -= 3
    for i, r in enumerate(rows):
        for c, s in zip(cols, r):
            pg.text(c, y, s, size=7, ha='left', va='top', weight='bold' if i == 0 else 'normal')
        y -= 5
        pg.line([(M + 3, y + 1.6), (M + 135, y + 1.6)], lw=THIN, color=GREY)
    pg.text(M + 3, y - 1, 'X depuis la face extérieure du côté gauche, Z depuis le dessous, boîtier vu de face ;', size=6.5, ha='left', va='top', color=GREY)
    pg.text(M + 3, y - 5, 'au dos, mêmes cotes vues de derrière.', size=6.5, ha='left', va='top', color=GREY)
    # Vue de face schématique, 1:2 : bois, panneau, vis.
    k = 0.4
    W, H, t, rb = q['W'], q['H'], q['t'], q['rb']
    pg.view(PW - M - 14 - W * k, M + 24, k, 'Vis des panneaux, boîtier vu de face — 1:2,5', title_dy=H * k + 21)
    pg.poly(pg.Ps([(0, 0), (0, H), (W, H), (W, 0)]), lw=LW, fill='#efe3cf')
    pg.poly(pg.Ps([(t - rb + .5, .5), (t - rb + .5, H - t + rb - .5), (W - t + rb - .5, H - t + rb - .5), (W - t + rb - .5, .5)]),
            lw=LW, fill='#2a2a2a')
    for x in (t, W - t):
        pg.line(pg.Ps([(x, 0), (x, H - t)]), lw=THIN, ls=(0, (2, 1.5)), color=GREY)
    pg.line(pg.Ps([(t, H - t), (W - t, H - t)]), lw=THIN, ls=(0, (2, 1.5)), color=GREY)
    pg.line(pg.Ps([(0, H), (t, H - t)]), lw=THIN, color=GREY)
    pg.line(pg.Ps([(W, H), (W - t, H - t)]), lw=THIN, color=GREY)
    for x in xs:
        for z in zs:
            pg.ax.add_patch(Circle(pg.P(x, z), 1.6, fc='white', ec=INK, lw=0.5, zorder=5))
    pg.dim(pg.P(0, H), pg.P(xs[0], H), 5, label=fmt(xs[0]))
    pg.dim(pg.P(0, H), pg.P(xs[1], H), 10.5, label=fmt(xs[1]))
    pg.dim(pg.P(0, H), pg.P(xs[2], H), 16, label=fmt(xs[2]))
    pg.dim(pg.P(W, 0), pg.P(W, zs[0]), 5, side=-1, label=fmt(zs[0]))
    pg.dim(pg.P(W, 0), pg.P(W, zs[1]), 11, side=-1, label=fmt(zs[1]))
    pg.text(*pg.P(W / 2, H / 2), 'façade', size=7, color='white')
    pg.save()


def main():
    os.makedirs(OUT, exist_ok=True)
    img = os.path.join(OUT, 'decoupe_teck_eclate.png')
    doc = App.openDocument(MODEL)                  # sans interface graphique : pas de maillage des panneaux
    q = read_model(doc)
    shapes = {n: doc.getObject(n).Shape.copy() for n in WOOD}
    App.closeDocument(doc.Name)
    render_exploded(shapes, img)
    path = os.path.join(OUT, 'decoupe_teck.pdf')
    pages = (page_debit, page_dessus, page_cotes, page_bas_gabarit, page_bas_coupes, page_montage)
    with PdfPages(path) as pdf:
        for i, page in enumerate(pages, 1):
            if page is page_debit:
                page(pdf, q, i, len(pages), img)
            else:
                page(pdf, q, i, len(pages))
        info = pdf.infodict()
        info['Title'] = 'Tuner 1975 — débit et usinage du teck'
    print('PDF : %s (%d pages) ; vue éclatée : %s' % (path, len(pages), img), flush=True)
    os._exit(0)          # FreeCADGui embarqué plante à la fermeture de l'interpréteur sur macOS


if __name__ == '__main__':
    main()
