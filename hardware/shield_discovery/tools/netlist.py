"""Lecture d'une netlist KiCad (format kicadsexpr) : {nom du réseau: {(ref, broche), ...}} et composants."""
from sexp import parse, find, first

def read(path):
    d = parse(open(path, encoding='utf-8').read())
    nets = {}
    for n in find(first(d, 'nets'), 'net'):
        name = first(n, 'name')[1]
        nets[name] = {(first(x, 'ref')[1], str(first(x, 'pin')[1])) for x in find(n, 'node')}
    comps = {}
    for c in find(first(d, 'components'), 'comp'):
        ref = first(c, 'ref')[1]
        comps[ref] = dict(value=first(c, 'value')[1], footprint=(first(c, 'footprint') or [None, ''])[1],
                          tstamp=str((first(c, 'tstamps') or first(c, 'tstamp') or [None, ''])[1]))
    return nets, comps
