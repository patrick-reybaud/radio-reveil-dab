"""Accès aux symboles des bibliothèques KiCad : définition aplatie et positions des broches."""
import os, copy
from sexp import parse, find, first, Sym

SYMDIR = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols'
_cache = {}

def lib(name):
    if name not in _cache:
        _cache[name] = parse(open(os.path.join(SYMDIR, name + '.kicad_sym'), encoding='utf-8').read())
    return _cache[name]

def raw(libname, sym):
    for s in find(lib(libname), 'symbol'):
        if s[1] == sym:
            return s
    raise KeyError(libname + ':' + sym)

def flat(libname, sym):
    """Symbole prêt pour lib_symbols : nom « lib:sym », héritage résolu."""
    s = copy.deepcopy(raw(libname, sym))
    ext = first(s, 'extends')
    if ext:
        parent = copy.deepcopy(flat(libname, ext[1]))
        pname = ext[1]
        # corps du parent, propriétés de l'enfant
        body = [e for e in parent[2:] if not (isinstance(e, list) and e[0] == 'property')]
        for e in body:
            if isinstance(e, list) and e[0] == 'symbol':
                e[1] = sym + e[1][len(pname):]
        props = [e for e in s[2:] if isinstance(e, list) and e[0] == 'property']
        pprops = {e[1]: e for e in parent[2:] if isinstance(e, list) and e[0] == 'property'}
        names = [p[1] for p in props]
        for k, v in pprops.items():
            if k not in names:
                props.append(v)
        s = [Sym('symbol'), sym] + [e for e in body if e[0] != 'symbol'] + props + [e for e in body if e[0] == 'symbol']
    s[1] = libname + ':' + sym
    return s

def pins(libname, sym, unit=1):
    """{numéro: (x, y, angle, longueur, nom, type)} dans le repère du symbole (Y vers le haut)."""
    s = flat(libname, sym)
    out = {}
    for sub in find(s, 'symbol'):
        u = int(sub[1].rsplit('_', 2)[-2])
        if u not in (0, unit):
            continue
        for p in find(sub, 'pin'):
            at = first(p, 'at'); ln = first(p, 'length')
            num = first(p, 'number')[1]; nm = first(p, 'name')[1]
            out[str(num)] = (float(at[1]), float(at[2]), int(float(at[3])) if len(at) > 3 else 0, float(ln[1]), str(nm), str(p[1]))
    return out
