#!/usr/bin/env python3
"""Compare la netlist extraite du schéma par KiCad à la table EXPECTED de gen_sch.py, et lance l'ERC."""
import os, sys, subprocess, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netlist, gen_sch
CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
d = sys.argv[1]
sch = os.path.join(d, gen_sch.NAME + '.kicad_sch')
os.makedirs(os.path.join(d, 'build'), exist_ok=True)
net = os.path.join(d, 'build', gen_sch.NAME + '.net')
subprocess.run([CLI, 'sch', 'export', 'netlist', '--format', 'kicadsexpr', '-o', net, sch], capture_output=True, text=True)
nets, comps = netlist.read(net)
exp = {k: {(r, str(p)) for r, p in v} for k, v in gen_sch.EXPECTED.items()}
ok = True
for name in sorted(set(nets) | set(exp)):
    a, b = nets.get(name, set()), exp.get(name, set())
    if name.startswith('unconnected-'):
        continue
    if a != b:
        ok = False
        print('ÉCART', name, '| en trop :', sorted(a - b), '| manque :', sorted(b - a))
unc = {n for name, v in nets.items() if name.startswith('unconnected-') for n in v}
expu = {(r, str(p)) for r, p in gen_sch.UNCONNECTED}
if unc != expu:
    ok = False
    print('ÉCART broches en l\'air | en trop :', sorted(unc - expu), '| manque :', sorted(expu - unc))
print('netlist : %d réseaux, %d composants → %s' % (len([n for n in nets if not n.startswith('unconnected-')]), len(comps), 'conforme' if ok else 'NON CONFORME'))
r = subprocess.run([CLI, 'sch', 'erc', '--format', 'json', '--severity-all', '-o', os.path.join(d, 'build', 'erc.json'), sch], capture_output=True, text=True)
e = json.load(open(os.path.join(d, 'build', 'erc.json')))
viol = [v for sh in e.get('sheets', []) for v in sh.get('violations', [])]
from collections import Counter
print('ERC :', len(viol), 'remarque(s)', dict(Counter((v['severity'], v['type']) for v in viol)))
for v in viol[:25]:
    print('   ', v['severity'], v['type'], '|', v['description'][:90], '|', '; '.join(i.get('description', '')[:60] for i in v.get('items', [])))
sys.exit(0 if ok else 1)
