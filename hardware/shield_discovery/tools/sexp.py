"""Lecture/écriture minimale des expressions S de KiCad."""
import re

class Sym(str):
    """Atome non quoté."""

_tok = re.compile(r'"(?:\\.|[^"\\])*"|[()]|[^\s()"]+')

def parse(text):
    toks = _tok.findall(text)
    pos = 0
    def rd():
        nonlocal pos
        t = toks[pos]; pos += 1
        if t == '(':
            lst = []
            while toks[pos] != ')':
                lst.append(rd())
            pos += 1
            return lst
        if t.startswith('"'):
            return bytes(t[1:-1], 'utf-8').decode('unicode_escape').encode('latin-1', 'backslashreplace').decode('utf-8', 'replace') if '\\' in t else t[1:-1]
        return Sym(t)
    out = []
    while pos < len(toks):
        out.append(rd())
    return out[0] if len(out) == 1 else out

def q(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n') + '"'

def dump(x, ind=0):
    if isinstance(x, list):
        simple = all(not isinstance(e, list) for e in x)
        if simple or len(dump_flat(x)) < 100:
            return dump_flat(x)
        pad = '\n' + '\t' * (ind + 1)
        head = dump(x[0], ind)
        return '(' + head + ''.join(pad + dump(e, ind + 1) for e in x[1:]) + '\n' + '\t' * ind + ')'
    if isinstance(x, Sym):
        return str(x)
    if isinstance(x, str):
        return q(x)
    if isinstance(x, float):
        s = ('%.4f' % x).rstrip('0').rstrip('.')
        return s if s not in ('-0', '') else '0'
    return str(x)

def dump_flat(x):
    if isinstance(x, list):
        return '(' + ' '.join(dump_flat(e) for e in x) + ')'
    return dump(x)

def find(lst, name):
    return [e for e in lst if isinstance(e, list) and e and e[0] == name]

def first(lst, name):
    r = find(lst, name)
    return r[0] if r else None
