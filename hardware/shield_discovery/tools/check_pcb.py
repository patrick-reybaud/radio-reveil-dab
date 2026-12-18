#!/usr/bin/env python3
"""Contrôle DRC du circuit avec kicad-cli et résumé par type. Usage : check_pcb.py <dossier> [--parity]"""
import json, os, subprocess, sys
from collections import Counter
CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
d = sys.argv[1]
pcb = os.path.join(d, 'shield_discovery.kicad_pcb')
args = [CLI, 'pcb', 'drc', '--format', 'json', '--severity-all', '--units', 'mm', '-o', os.path.join(d, 'build', 'drc.json')]
if '--parity' in sys.argv:
    args.append('--schematic-parity')
r = subprocess.run(args + [pcb], capture_output=True, text=True)
j = json.load(open(os.path.join(d, 'build', 'drc.json')))
X0, Y0 = 120.0, 70.0
def pos(v):
    it = v.get('items', [])
    if not it: return ''
    p = it[0].get('pos', {})
    return '(u %.2f, v %.2f)' % (p.get('x', 0) - X0, p.get('y', 0) - Y0)
viol = j.get('violations', [])
unc = j.get('unconnected_items', [])
par = j.get('schematic_parity', [])
print('DRC : %d violation(s), %d liaison(s) non routée(s), %d écart(s) avec le schéma' % (len(viol), len(unc), len(par)))
print('  ', dict(Counter((v['severity'], v['type']) for v in viol)))
lim = int(os.environ.get('LIM', '30'))
for v in viol[:lim]:
    print('   ', v['severity'], v['type'], pos(v), '|', v['description'][:70], '|', ' / '.join(i.get('description', '')[:45] for i in v.get('items', [])))
if '--unconnected' in sys.argv:
    for v in unc[:lim]:
        print('    non routé', pos(v), ' / '.join(i.get('description', '')[:50] for i in v.get('items', [])))
for v in par[:lim]:
    print('    parité', v['description'][:80], ' / '.join(i.get('description', '')[:50] for i in v.get('items', [])))
errs = [v for v in viol if v['severity'] == 'error']
sys.exit(1 if (errs or unc or par) else 0)
