"""Petit générateur de schémas KiCad (format 20250114) : symboles des bibliothèques standard,
fils, étiquettes, jonctions. Coordonnées en mm, Y vers le bas, sur la grille de 1,27 mm."""
import math, uuid, copy
import symlib
from sexp import Sym, dump, find, first

_uuid_n = [0]

def U():
    """Identifiants reproductibles : le fichier ne change pas d'une génération à l'autre."""
    _uuid_n[0] += 1
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "tuner1975/shield_discovery/%d" % _uuid_n[0]))

def S(*a):
    return [Sym(a[0])] + list(a[1:])

def r3(v):
    return round(v + 0.0, 4)

def transform(px, py, rot=0, mirror=None):
    """Position d'un point du symbole (repère bibliothèque, Y vers le haut) par rapport à l'ancre, dans le schéma."""
    dx, dy = px, -py
    a = math.radians(rot)
    c, s = round(math.cos(a)), round(math.sin(a))
    dx, dy = dx * c + dy * s, -dx * s + dy * c
    # le miroir s'applique après la rotation (vérifié sur la netlist de KiCad)
    if mirror == 'y':
        dx = -dx
    elif mirror == 'x':
        dy = -dy
    return (dx, dy)

class Sch:
    def __init__(self, title, paper="A3", project="shield", rev="1.0", date="", company=""):
        _uuid_n[0] = 0
        self.uuid = U()
        self.project = project
        self.title, self.paper, self.rev, self.date, self.company = title, paper, rev, date, company
        self.libsyms = {}
        self.items = []
        self.parts = {}       # ref -> dict
        self.wire_pts = []    # extrémités de fils, pour les jonctions
        self.pin_pts = []
        self.pwr_n = 0

    def _lib(self, lib, sym):
        key = lib + ':' + sym
        if key not in self.libsyms:
            self.libsyms[key] = symlib.flat(lib, sym)
        return key

    def place(self, ref, lib, sym, x, y, rot=0, mirror=None, value=None, footprint="", fields=None, dnp=False,
              ref_at=None, val_at=None, hide_value=False, in_bom=True, unit=1):
        key = self._lib(lib, sym)
        pins = symlib.pins(lib, sym, unit)
        value = value if value is not None else sym
        e = S('symbol', S('lib_id', key), S('at', r3(x), r3(y), rot))
        if mirror:
            e.append(S('mirror', Sym(mirror)))
        e += [S('unit', unit), S('exclude_from_sim', Sym('no')), S('in_bom', Sym('yes' if in_bom else 'no')), S('on_board', Sym('yes')),
              S('dnp', Sym('yes' if dnp else 'no')), S('uuid', U())]
        def prop(name, val, at, hide=False, just=None):
            eff = S('effects', S('font', S('size', 1.27, 1.27)))
            if just:
                eff.append(S('justify', *[Sym(j) for j in just.split()]))
            if hide:
                eff.append(S('hide', Sym('yes')))
            ang = at[2] if len(at) > 2 else 0
            if rot in (90, 270):
                ang = (ang + 90) % 180      # le texte tourne avec le symbole : on le remet à l'horizontale
            return S('property', name, val, S('at', r3(at[0]), r3(at[1]), ang), eff)
        ra = ref_at or (x + 2.54, y - 1.27, 0, 'left')
        va = val_at or (x + 2.54, y + 1.27, 0, 'left')
        e.append(prop('Reference', ref, ra, hide=ref.startswith('#'), just=ra[3] if len(ra) > 3 else None))
        e.append(prop('Value', value, va, hide=hide_value, just=va[3] if len(va) > 3 else None))
        e.append(prop('Footprint', footprint, (x, y), hide=True))
        e.append(prop('Datasheet', '', (x, y), hide=True))
        e.append(prop('Description', '', (x, y), hide=True))
        for k, v in (fields or {}).items():
            e.append(prop(k, v, (x, y), hide=True))
        for num in pins:
            e.append(S('pin', num, S('uuid', U())))
        e.append(S('instances', S('project', self.project, S('path', '/' + self.uuid, S('reference', ref), S('unit', unit)))))
        self.items.append(e)
        P = {}
        for num, (px, py, pa, plen, pname, ptype) in pins.items():
            dx, dy = transform(px, py, rot, mirror)
            P[num] = (r3(x + dx), r3(y + dy))
            self.pin_pts.append(P[num])
        self.parts[ref] = dict(pins=P, x=x, y=y, rot=rot, lib=lib, sym=sym, value=value, footprint=footprint, dnp=dnp)
        return P

    def pin(self, ref, num):
        return self.parts[ref]['pins'][str(num)]

    def wire(self, *pts):
        pts = [(r3(x), r3(y)) for x, y in pts]
        for a, b in zip(pts, pts[1:]):
            if a == b:
                continue
            assert a[0] == b[0] or a[1] == b[1], ("fil oblique", a, b)
            self.items.append(S('wire', S('pts', S('xy', a[0], a[1]), S('xy', b[0], b[1])), S('stroke', S('width', 0), S('type', Sym('default'))), S('uuid', U())))
            self.wire_pts += [a, b]
        return pts[-1]

    def label(self, name, x, y, rot=0, just='left bottom'):
        self.items.append(S('label', name, S('at', r3(x), r3(y), rot), S('effects', S('font', S('size', 1.27, 1.27)), S('justify', *[Sym(j) for j in just.split()])), S('uuid', U())))
        self.wire_pts.append((r3(x), r3(y)))

    def nc(self, x, y):
        self.items.append(S('no_connect', S('at', r3(x), r3(y)), S('uuid', U())))

    def power(self, sym, x, y, rot=0):
        self.pwr_n += 1
        ref = '#PWR%03d' % self.pwr_n if sym != 'PWR_FLAG' else '#FLG%03d' % self.pwr_n
        dy = {0: -3.81 if sym != 'GND' else 5.08, 180: 3.81 if sym != 'GND' else -5.08}.get(rot, 0)
        return self.place(ref, 'power', sym, x, y, rot, value=sym, val_at=(x, y + dy, 0), in_bom=False)

    def text(self, s, x, y, size=1.8, bold=False):
        font = S('font', S('size', size, size))
        if bold:
            font.append(S('bold', Sym('yes')))
        self.items.append(S('text', s, S('exclude_from_sim', Sym('no')), S('at', r3(x), r3(y), 0), S('effects', font, S('justify', Sym('left'), Sym('bottom'))), S('uuid', U())))

    def box(self, x0, y0, x1, y1):
        self.items.append(S('rectangle', S('start', r3(x0), r3(y0)), S('end', r3(x1), r3(y1)), S('stroke', S('width', 0.2), S('type', Sym('dash'))), S('fill', S('type', Sym('none'))), S('uuid', U())))

    def junctions(self):
        from collections import Counter
        c = Counter(self.wire_pts)
        pins = Counter(self.pin_pts)
        out = []
        for p, n in c.items():
            if n + pins.get(p, 0) >= 3:
                out.append(S('junction', S('at', p[0], p[1]), S('diameter', 0), S('color', 0, 0, 0, 0), S('uuid', U())))
        return out

    def render(self):
        doc = S('kicad_sch', S('version', 20250114), S('generator', 'eeschema'), S('generator_version', '9.0'), S('uuid', self.uuid), S('paper', self.paper),
                S('title_block', S('title', self.title), S('date', self.date), S('rev', self.rev), S('company', self.company)),
                [Sym('lib_symbols')] + [self.libsyms[k] for k in sorted(self.libsyms)])
        doc += self.junctions() + self.items
        doc += [S('sheet_instances', S('path', '/', S('page', '1'))), S('embedded_fonts', Sym('no'))]
        return dump(doc) + '\n'
