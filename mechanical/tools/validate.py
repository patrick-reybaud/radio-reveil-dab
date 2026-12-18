"""Physical interface checks on the saved CAD document, using FreeCAD/OCC."""
import hashlib
import math
from pathlib import Path
import FreeCAD as App
import Part

from acoustics import port_tuning


def validate(doc, tuner):
    p = {alias: float(doc.Params.get(alias)) for alias, value, _ in tuner.PARAMS if value is not None}
    errors, checks = [], []
    def require(condition, description):
        (checks if condition else errors).append(description)
    def near(a, b):
        a = a.Value if hasattr(a, 'Value') else a
        b = b.Value if hasattr(b, 'Value') else b
        return abs(a-b) < .01
    bodies = [doc.getObject(n) for n in ('Dessus', 'Dessous', 'Cote_G', 'Cote_D', 'Facade', 'Dos')]
    for b in bodies:
        require(not b.Shape.isNull() and b.Shape.isValid() and len(b.Shape.Solids) == 1, b.Name + ' : solide valide et unique')
    require(not [o.Name for o in doc.Objects if 'Invalid' in o.State or 'Error' in o.State], 'Recalcul sans erreur')
    source = Path(tuner.HERE) / tuner.DISCO_STEP
    require(doc.Disco.SourceSHA256 == hashlib.sha256(source.read_bytes()).hexdigest(), 'Discovery : empreinte du STEP source conservée')
    require(not doc.getObject('MB1248_composants_dos'), 'Discovery : aucun modèle de secours')
    comps = tuner.walk_solids(doc.Composants)
    inner=Part.makeBox(p['larg']-2*p['t_w'],p['Dw']-2*(p['rec']+p['t_d']),p['haut']-p['t_w']-p['t_b'],App.Vector(p['t_w'],p['rec']+p['t_d'],p['t_b']))
    boards = {o.Label.split()[0]: comps[o.Name][0] for o in doc.Objects if o.Label.startswith(('MB1248', 'MB1166'))}
    require(set(boards) == {'MB1248', 'MB1166'}, 'Discovery : deux cartes importées')
    if set(boards) == {'MB1248', 'MB1166'}:
        bb = boards['MB1166'].BoundBox
        require(near(bb.YMin, p['rec']), 'LCD : verre affleurant à la façade')
        require(near(bb.XLength, 127) and near(bb.ZLength, 59.74), 'MB1166 : dimensions source 127 x 59,74')
        require(near(boards['MB1248'].BoundBox.ZLength, 88), 'MB1248 : hauteur source 88 mm')
    f, b = doc.Facade.Shape.BoundBox, doc.Dos.Shape.BoundBox
    require(near(p['t_d'],1.6) and near(f.YLength,p['t_d']) and near(b.YLength,p['t_d']), 'Panneaux : circuits imprimés de 1,6 mm à l’avant et à l’arrière')
    require(all(near(getattr(f, k), getattr(b, k)) for k in ('XMin', 'XMax', 'ZMin', 'ZMax', 'YLength')), 'Panneaux : contours extérieurs et épaisseurs identiques')
    require(near(f.YMin,2) and near(p['Dw']-b.YMax,2), 'Panneaux : retrait réduit à 2 mm aux deux extrémités')
    require(near(doc.Feuillure_Dessus.Length,p['rec']+p['t_d']) and near(doc.Feuillure_ar_Dessus.Length,p['rec']+p['t_d']) and near(p['rec']+p['t_d'],3.6), 'Bois : profondeur des deux feuillures de 3,6 mm, retrait de 2 mm plus panneau de 1,6 mm')
    arcs=[g for g in doc.Esq_Fenetre.Geometry if hasattr(g,'Radius')]
    require(len(arcs)==4 and all(near(g.Radius,p['win_r']) for g in arcs) and near(p['win_r'],p['glass_r']+p['win_clear']), 'Écran : quatre coins circulaires au rayon du verre plus le jeu')
    require(boards['MB1166'].common(doc.Facade.Shape).Volume<.001, 'Écran : aucune interférence entre le verre source et la découpe arrondie')
    # Demande de l'utilisateur du 06/12/2026 : visserie noire, têtes cylindriques à six pans creux, même
    # diamètre partout, y compris pour l'écran et le haut-parleur. Les vis des pieds sont celles du lot.
    screws=[o for o in doc.Objects if hasattr(o,'TypeTete') and not o.Name.startswith('Vis_pied')]
    require(len(screws)>=40 and all(o.TypeTete=='cylindrique' for o in screws), 'Visserie d’assemblage : toutes les têtes sont cylindriques à six pans creux')
    hardware=screws+[o for o in doc.Objects if o.Name.startswith(('Ecrou_','Rondelle_'))]
    require(all(max(o.Couleur[:3])<.1 for o in hardware), 'Visserie d’assemblage : vis, écrous et rondelles noirs')
    odd=sorted(o.Name for o in screws if abs(o.Diametre-3)>.001)
    require(odd==['Vis_C8_0','Vis_C8_1'] and all(abs(doc.getObject(n).Diametre-2.5)<.001 for n in odd), 'Visserie d’assemblage : un seul diamètre, M3 ou Ø3, sauf les deux vis M2,5 imposées par la bride de la C8')
    pairs=[(comps['Vis_%s_dos%d'%(n,i)][0],comps['Vis_%s_pcb%d'%(n,i)][0]) for n in ('AMP','ESP') for i in range(4)]
    require(all(a.common(b).Volume<.001 and a.BoundBox.YMin-b.BoundBox.YMax>=.3 for a,b in pairs), 'Entretoises de l’ampli et de l’ESP32 : les deux vis opposées ne se rencontrent pas dans l’entretoise')
    m3_front=[(p['screw_xc']+sx*p['screw_dx'],z) for sx in (-1,1) for z in (p['vis_z1'],p['vis_z2'])]+[(p['spk_x']+sx*p['spk_hole_r'],p['spk_z']+sz*p['spk_hole_r']) for sx in (-1,1) for sz in (-1,1)]
    def facade_hole(x,z,r):
        return Part.makeCylinder(r,p['t_d']+2,App.Vector(x,p['rec']-1,z),App.Vector(0,1,0)).common(doc.Facade.Shape).Volume<.001
    require(near(p['screw_hole'],3.4) and near(p['spk_screw'],3.4) and all(facade_hole(x,z,1.68) and not facade_hole(x,z,1.9) for x,z in m3_front), 'Façade : les huit perçages des vis d’écran et du haut-parleur sont des passages M3 de Ø3,4, comme les autres')
    # Relevé utilisateur du 06/12/2026 : verre de 106,9 x 59,7 mm ; la fenêtre ajoute win_clear de chaque côté.
    require(near(p['glass_larg'],106.9) and near(p['glass_haut'],59.7) and p['win_clear']>=.3 and near(p['win_x1']-p['win_x0'],p['glass_larg']+2*p['win_clear']) and near(p['win_z1']-p['win_z0'],p['glass_haut']+2*p['win_clear']), 'Écran : verre de 106,9 x 59,7 mm (relevé), fenêtre plus grande de 0,3 mm au moins de chaque côté')
    # Relevé utilisateur du 06/12/2026 sur la carte : entraxes 116,5 x 37,5 mm, vis du bas à 5 mm au-dessus du bas de l'écran,
    # écran centré sur les perçages.
    glass_bottom=p['z_c']+min(p['flip']*p['glass_z0'],p['flip']*p['glass_z1'])
    require(near(2*p['screw_dx'],116.5) and near(abs(p['vis_z1']-p['vis_z2']),37.5) and near(min(p['vis_z1'],p['vis_z2'])-glass_bottom,5) and near(p['screw_xc'],(p['win_x0']+p['win_x1'])/2), 'Écran : quatre vis aux entraxes 116,5 x 37,5 mm, vis du bas à 5 mm au-dessus du bas de l’écran, écran centré sur les perçages (relevé)')
    require(all(n in comps for i in range(4) for n in ('Vis_HP%d'%i,'Rondelle_HP%d'%i,'Ecrou_HP%d'%i)) and all(comps['Vis_HP%d'%i][0].BoundBox.YMax>comps['Ecrou_HP%d'%i][0].BoundBox.YMax for i in range(4)), 'Haut-parleur : quatre vis M3 x 16, rondelle et écrou derrière le cadre, vis plus longue que l’empilement')
    require(not [o for o in doc.Objects if o.Name.startswith('Fraisage_HP')], 'Haut-parleur : fraisages supprimés')
    # Onglets à 45° entre le dessus et les côtés : remis le 07/12/2026 à la demande de l'utilisateur (coupes droites
    # du 06/12 au 07/12). Les perçages des panneaux, fabriqués par JLCPCB, ne bougent pas : les deux vis de coin
    # du haut de chaque panneau ont donc leur axe dans le plan de l'onglet (avertissement plus bas).
    wood={n:doc.getObject(n).Shape for n in ('Dessus','Dessous','Cote_G','Cote_D')}
    W,H,t=p['larg'],p['haut'],p['t_w']
    top=wood['Dessus'].BoundBox
    c=p['r_top']*(1-1/math.sqrt(2))      # l'arrondi coupe l'onglet à c du coin extérieur, en X comme en Z
    require(near(top.XMin,c) and near(top.XMax,W-c) and near(top.ZMin,H-t) and near(top.ZMax,H) and all(near(wood[n].BoundBox.ZMin,-p.get('t_bs',0)) and near(wood[n].BoundBox.ZMax,H-c) for n in ('Cote_G','Cote_D')), 'Bois : dessus de %g mm et côtés de %g mm à la pointe des onglets, arrondis R%g à cheval sur l’onglet'%(W,H,p['r_top']))
    def owner(x,z):
        pt=App.Vector(x,p['Dw']/2,z)
        return [n for n,w in wood.items() if w.isInside(pt,1e-6,False)]
    s=1/math.sqrt(2)      # sondes à 1 mm de part et d'autre du plan de l'onglet, à mi-profondeur, le long de l'onglet
    probes=[(owner(x,z),n) for u in (t/2,3*t/4) for (x,z,n) in ((u+s,H-u+s,'Dessus'),(u-s,H-u-s,'Cote_G'),(W-u-s,H-u+s,'Dessus'),(W-u+s,H-u-s,'Cote_D'))]
    require(all(found==[n] for found,n in probes) and wood['Dessus'].common(wood['Cote_G']).Volume<.001 and wood['Dessus'].common(wood['Cote_D']).Volume<.001
            and abs(wood['Cote_G'].Volume-wood['Cote_D'].Volume)<1, 'Bois : onglets à 45° entre le dessus et chaque côté, du coin extérieur au coin intérieur, sans recouvrement')
    ps=tuner.panel_screws(p)
    require(len(ps)==6 and len({round(x,3) for x,z in ps})==3 and len({round(z,3) for x,z in ps})==2, 'Panneaux : six vis chacun, quatre aux coins et une au milieu de chaque grand côté')
    for x,z in ps:
        for panel in (doc.Facade, doc.Dos):
            probe = Part.makeCylinder(1.6, 5, App.Vector(x, panel.Shape.BoundBox.YMin-1, z), App.Vector(0,1,0))
            require(probe.common(panel.Shape).Volume < .001, panel.Name + ' : trou de vis traversant %.1f/%.1f' % (x,z))
    panel_screw_names=sorted(n for n in comps if n.startswith(('Vis_coin','Vis_long')))
    in_boards={n:sorted(b for b,w in wood.items() if comps[n][0].common(w).Volume>.001) for n in panel_screw_names}
    def expected(n):
        bb=comps[n][0].BoundBox
        high,side=bb.Center.z>H/2,('Cote_G' if bb.Center.x<W/2 else 'Cote_D')
        if n.startswith('Vis_long'):
            return ['Dessus'] if high else ['Dessous']
        return sorted([side,'Dessus']) if high else [side]
    require(len(panel_screw_names)==12 and all(in_boards[n]==expected(n) for n in panel_screw_names), 'Panneaux : vis de coin du haut à cheval sur le dessus et un côté (plan de l’onglet), vis de coin du bas dans les côtés, vis du milieu dans le dessus et dans le chant de la planche du bas')
    hosts={n:' + '.join(v) for n,v in in_boards.items()}
    grip=p['panel_screw']-p['t_d']
    tips=[abs((s.BoundBox.YMax if s.BoundBox.YMin<p['Dw']/2 else p['Dw']-s.BoundBox.YMin)-(p['rec']+p['t_d']+grip))<.01 for s in (comps[n][0] for n in panel_screw_names)]
    require(6<=grip<=10.5 and len(tips)==12 and all(tips), 'Panneaux : vis de %g mm, prise de %g mm dans le bois (2 à 3,5 diamètres), pour les douze vis'%(p['panel_screw'],grip))
    mitre=lambda x,z: abs(x+z-H)/math.sqrt(2) if x<W/2 else abs(z-x-H+W)/math.sqrt(2)      # axe de vis -> plan de l'onglet le plus proche
    high_corners=[(x,z) for x,z in ps if z>H/2 and min(x,W-x)<t]
    mitre_axis=max(mitre(x,z) for x,z in high_corners)
    others=[(x,z) for x,z in ps if (x,z) not in high_corners]
    joint_gap=min(min(min(abs(x-t),abs(x-W+t)) for x,z in others), min(mitre(x,z) for x,z in others if z>H/2))-1.5
    require(len(high_corners)==2 and joint_gap>=1.5, 'Panneaux : hors coins du haut, au moins 1,5 mm de bois entre le fût Ø3 d’une vis et le joint le plus proche')
    # Pieds sourcing map 15 x 8 mm vissés sous la planche du bas (demande de l'utilisateur du 06/12/2026).
    feet=[comps['Pied%d'%i][0] for i in range(4) if 'Pied%d'%i in comps]
    bottom=wood['Dessous'].BoundBox
    require(len(feet)==4 and all(near(s.BoundBox.ZMax,-p.get('t_bs',0)) and near(s.BoundBox.ZMin,-p.get('t_bs',0)-p['foot_h']) and near(s.BoundBox.XLength,p['foot_d']) for s in feet), 'Pieds : quatre pieds Ø%g x %g mm, appuyés sous le bois'%(p['foot_d'],p['foot_h']))
    require(len(feet)==4 and all(s.BoundBox.XMin>=bottom.XMin and s.BoundBox.XMax<=bottom.XMax and s.BoundBox.YMin>=bottom.YMin and s.BoundBox.YMax<=bottom.YMax for s in feet), 'Pieds : entièrement sous la planche du bas')
    require(len(feet)==4 and all(s.common(b.Shape).Volume<.001 for s in feet for b in bodies), 'Pieds : aucune interférence du caoutchouc avec le boîtier')
    # Bouton marche/arrêt de façade (choix de l'utilisateur du 06/12/2026) : Gebildet 12 mm momentané,
    # centré au-dessus de l'écran, à la place de la rallonge imprimée sur le bouton bleu B1.
    bx,bz,y_back=p['pb_x'],p['pb_z'],p['rec']+p['t_d']
    def facade_free(x,z,r):
        return Part.makeCylinder(r,p['t_d']+2,App.Vector(x,p['rec']-1,z),App.Vector(0,1,0)).common(doc.Facade.Shape).Volume<.001
    require(facade_free(bx,bz,p['pb_hole']/2-.02) and not facade_free(bx,bz,p['pb_hole']/2+.3), 'Bouton : perçage de la façade traversant, au Ø de Params, sur l’axe de Params')
    require(len(doc.Esq_Bouton.Geometry)==1 and len(doc.Esq_Bouton.ExpressionEngine)==3, 'Bouton : perçage coté par des expressions de Params (centre et Ø)')
    require(not any(doc.getObject(n) for n in ('Poussoir','Esq_Poussoir','Poussoir_bouton','Rallonge_bouton')), 'Bouton : rallonge imprimée et son perçage supprimés')
    full=Part.makeCylinder(p['btn_cap']/2,p['t_d'],App.Vector(p['btn_x'],p['rec'],p['btn_z']),App.Vector(0,1,0))
    require(near(full.common(doc.Facade.Shape).Volume,full.Volume), 'Bouton : façade pleine devant le bouton bleu B1 de la carte')
    button={n:comps[n][0] for n in ('Bouton_corps','Bouton_poussoir','Bouton_ecrou','Bouton_broches') if n in comps}
    require(len(button)==4 and near(button['Bouton_corps'].BoundBox.YMin,p['rec']-p['pb_head_h']) and near(button['Bouton_ecrou'].BoundBox.YMin,y_back) and all(s.common(doc.Facade.Shape).Volume<.001 for s in button.values()), 'Bouton : tête contre la face avant, écrou contre la face arrière, aucun volume dans le Dibond')
    require(p['pb_head_d']>=p['pb_hole']+1.5 and p['pb_nut']>=p['pb_hole']+1.5, 'Bouton : la tête et l’écrou recouvrent le perçage')
    head_gap=bz-p['win_z1']-p['pb_head_d']/2
    require(near(bx,p['win_xc']) and near(bz-p['win_z1'],p['haut']-p['t_w']+p['rb']-bz) and head_gap>=10, 'Bouton : centré au-dessus de l’écran, à mi-hauteur entre le verre et le bois du dessus, tête à 10 mm au moins du verre')
    nut_r=p['pb_nut']/math.sqrt(3)
    require(bz+nut_r+3<=p['haut']-p['t_w'] and min(math.hypot(bx-x,bz-z) for x,z in ps)>nut_r+10, 'Bouton : écrou accessible, à 3 mm au moins sous le bois du dessus et à plus de 10 mm des vis du panneau')
    behind=Part.makeCylinder(nut_r+1,p['y_din']-y_back,App.Vector(bx,y_back,bz),App.Vector(0,1,0))
    stops=[s.common(behind) for n,(s,_,k) in comps.items() if k!='Bouton_facade' and s.BoundBox.intersect(behind.BoundBox)]
    button_len=p['pb_body']+p['pb_pins']-p['t_d']
    button_free=min([c.BoundBox.YMin for c in stops if c.Volume>.01]+[p['y_din']])-y_back-button_len
    require(near(max(s.BoundBox.YMax for s in button.values())-y_back,button_len) and button_free>=20, 'Bouton : au moins 20 mm libres derrière les broches pour les fils')
    cap=Part.makeCylinder(p['btn_cap']/2,p['glass_to_pcb'],App.Vector(p['btn_x'],y_back,p['btn_z']),App.Vector(0,1,0))
    b1=[c for c in (s.common(cap) for s in boards.values()) if c.Volume>.01]
    b1_gap=min(c.BoundBox.YMin for c in b1)-y_back if b1 else None
    foot_screws=[comps['Vis_pied%d'%i][0] for i in range(4) if 'Vis_pied%d'%i in comps]
    require(len(foot_screws)==4 and all(s.BoundBox.ZMin>-p.get('t_bs',0)-p['foot_h'] and 3-p.get('t_bs',0)<=s.BoundBox.ZMax<=p['t_b']-2 and s.common(wood['Dessous']).Volume>1 for s in foot_screws), 'Pieds : vis en retrait du sol, au moins 3 mm dans la planche du bas et 2 mm de bois au-dessus de la pointe')
    require(len(foot_screws)==4 and all(a.distToShape(comps[n][0])[0]>5 for a in foot_screws for n in panel_screw_names), 'Pieds : vis à plus de 5 mm des vis des panneaux')
    # Demande de l'utilisateur du 06/12/2026 : pas de plaque intermédiaire ni de montage protégé côté
    # alimentation ; tout est fixé directement au dos, sans qu'un module en recouvre un autre.
    require(not [o.Name for o in doc.Objects if o.Name.startswith(('Capot_secteur','Protection_secteur','Doublure_isolante','Cale_IRM'))], 'Secteur : ni capot, ni doublure, ni cales sous l’alimentation')
    require(near(comps['IRM30_semelle'][0].BoundBox.YMax,p['y_din']) and near(comps['DCDC_pattes'][0].BoundBox.YMax,p['y_din']), 'Alimentation : semelle de l’IRM et pattes du convertisseur directement contre le dos')
    merge={'Entretoises_ampli':'Ampli_TPA3118','Cable_SMB':'SMA_antenne'}
    on_back=('IRM_30_12ST','DCDC_12_5V','ESP32_Audio_Kit','Ampli_TPA3118','DAB_PCB_nu','Porte_fusible','Embase_C8','Event_bass_reflex','SMA_antenne')
    footprints={}
    for n,(s,_,k) in comps.items():
        k=merge.get(k,k)
        if k not in on_back or s.BoundBox.YMin>=p['y_din']-.01:      # ce qui est entièrement derrière le dos ne compte pas
            continue
        bb=(s if s.BoundBox.YMax<=p['y_din']+.01 else s.common(inner)).BoundBox
        x0,x1,z0,z1=footprints.get(k,(1e9,-1e9,1e9,-1e9))
        footprints[k]=(min(x0,bb.XMin),max(x1,bb.XMax),min(z0,bb.ZMin),max(z1,bb.ZMax))
    def spacing(a,b):
        """Écart entre deux emprises rectangulaires sur le dos ; négatif si elles se recouvrent."""
        dx,dz=max(a[0]-b[1],b[0]-a[1]),max(a[2]-b[3],b[2]-a[3])
        return max(dx,dz) if min(dx,dz)<0 else math.hypot(dx,dz)
    spacings={'%s / %s'%(a,b):spacing(footprints[a],footprints[b]) for a in sorted(footprints) for b in sorted(footprints) if a<b}
    require(set(footprints)==set(on_back) and min(spacings.values())>0, 'Dos : aucune emprise de module n’en recouvre une autre, en projection sur le panneau')
    require(p['c8_z']+p['c8_body_h']/2 < p['haut']/2, 'C8 : arrivée secteur dans la moitié basse')
    irm = comps['IRM30_semelle'][0].BoundBox
    require(near(irm.XLength,91) and near(irm.ZLength,39.5) and irm.ZMax < p['haut']/2, 'IRM : grand axe horizontal, entièrement dans la moitié basse')
    dab_amp_gap=p['dongle_z']-p['amp_z']-p['amp_d']
    require(dab_amp_gap >= 35, 'DAB / ampli classe D : au moins 35 mm verticalement (cible d’implantation)')
    ant=comps['ESP_A1S_antenne'][0].BoundBox
    dc=comps['DCDC_corps'][0].BoundBox
    wifi_gap=comps['DCDC_corps'][0].distToShape(comps['ESP_A1S_antenne'][0])[0]
    require(wifi_gap>40, 'Convertisseur / antenne Wi-Fi : plus de 40 mm en distance 3D')
    require(dc.ZMin >= irm.ZMax+12-.01 and dc.XMin>=irm.XMin-.01 and dc.XMax<=irm.XMax and dc.ZLength>dc.XLength, 'Convertisseur 5 V : debout au-dessus du 12 V, corps à 12 mm au moins de l’IRM')
    dab=comps['DAB_PCB'][0]
    require(near(dab.BoundBox.XLength,50.5) and near(dab.BoundBox.ZLength,17), 'DAB nu : PCB de 50,5 x 17 mm hors connectique')
    positions=tuner.dongle_notches(p)
    require(near(max(x for x,z in positions)-min(x for x,z in positions),45.2) and near(max(z for x,z in positions)-min(z for x,z in positions),16), 'DAB : quatre encoches aux entraxes 45,2 x 16 mm')
    require(near(p['dongle_notch'],2), 'DAB : largeur des encoches confirmée à 2 mm')
    require(not doc.getObject('Dongle_corps') and not doc.getObject('Colliers_dongle'), 'DAB : boîtier plastique et anciens perçages de colliers supprimés')
    # Fixation retirée à la demande de l'utilisateur (06/12/2026) : le PCB nu marque seulement l'emplacement.
    require([o.Name for o in doc.DAB_PCB_nu.Group]==['DAB_PCB'] and not [o for o in doc.Objects if o.Name.startswith(('Fix_DAB','Vis_DAB','DAB_entretoise','DAB_rondelle','DAB_adhesif'))], 'DAB : aucune fixation modélisée (ni adhésif, ni visserie, ni entretoise)')
    footprint=Part.makeBox(p['dongle_w'],p['t_d']+2,p['dongle_d'],App.Vector(p['dongle_x'],p['y_din']-1,p['dongle_z']))
    require(near(footprint.common(doc.Dos.Shape).Volume,p['dongle_w']*p['dongle_d']*p['t_d']), 'DAB : dos plein, sans perçage, sous tout le PCB')
    for i,(x,z) in enumerate(positions):
        probe=Part.makeCylinder(.9,5,App.Vector(x,p['y_dout']+1,z),App.Vector(0,-1,0))
        require(near(probe.common(doc.Dos.Shape).Volume,p['t_d']*3.141592653589793*.9**2),'DAB : dos non percé sous l’encoche %d'%i)
        # Verify an open notch towards the nearest long edge, not a closed round hole.
        edge_z=p['dongle_z'] if z<p['dongle_z']+p['dongle_d']/2 else p['dongle_z']+p['dongle_d']
        channel=Part.makeBox(.2,p['dongle_t']+2,abs(edge_z-z)+.2,App.Vector(x-.1,p['y_din']-p['dongle_gap']-p['dongle_t']-1,min(z,edge_z)-.1))
        require(channel.common(dab).Volume<.001,'DAB : encoche ouverte vers le bord du PCB, position %d'%i)
    # ESP32-Audio-Kit : contour et trous du relevé MAPA, perçages du dos au droit des trous du PCB.
    esp=comps['ESP_PCB'][0]
    eb=esp.BoundBox
    require(near(eb.XLength,82) and near(eb.ZLength,68) and near(eb.YLength,1.6), 'ESP32 : PCB de 82 x 68 x 1,6 mm (relevé MAPA)')
    require(near(eb.XMin,p['esp_x']) and near(eb.ZMin,p['esp_z']) and near(eb.YMax,p['y_din']-p['esp_standoff']), 'ESP32 : PCB à la position de Params, sur ses entretoises')
    eh=tuner.esp_holes(p)
    ex,ez=sorted({x for x,z in eh}),sorted({z for x,z in eh})
    require(len(ex)==2 and len(ez)==2 and near(ex[1]-ex[0],75) and near(ez[1]-ez[0],61), 'ESP32 : quatre perçages aux entraxes 75 x 61 mm')
    require(near(ex[0]-eb.XMin,3.5) and near(eb.XMax-ex[1],3.5) and near(ez[0]-eb.ZMin,3.5) and near(eb.ZMax-ez[1],3.5), 'ESP32 : perçages à 3,5 mm des quatre bords du PCB')
    for i,(x,z) in enumerate(eh):
        probe=Part.makeCylinder(1.55,p['t_d']+p['esp_standoff']+p['esp_t']+4,App.Vector(x,p['y_dout']+1,z),App.Vector(0,-1,0))
        so=comps['ESP_entretoise%d'%i][0].BoundBox
        require(probe.common(doc.Dos.Shape).Volume<.001 and probe.common(esp).Volume<.001, 'ESP32 : perçage du dos et trou du PCB traversants et alignés, position %d'%i)
        require(near(so.Center.x,x) and near(so.Center.z,z) and near(so.YMax,p['y_din']) and near(so.YMin,eb.YMax), 'ESP32 : entretoise sur l’axe du perçage, du dos au PCB, position %d'%i)
    require(len(doc.Esq_Fix_ESP32.Geometry)==4 and len(doc.Esq_Fix_ESP32.ExpressionEngine)==12, 'ESP32 : les quatre perçages sont cotés par des expressions de Params')
    require(p['esp_so_d']<=p['esp_pad'] and p['esp_standoff']>=p['esp_below'], 'ESP32 : entretoises dans les pastilles d’appui, soudures dégagées sous le PCB')
    require(near(ant.ZMax,p['esp_top']) and near(ant.ZMax-eb.ZMax,6), 'ESP32 : antenne du module en haut, 6 mm au-delà du PCB')
    usb,jack,keys,gpio=(comps[n][0].BoundBox for n in ('ESP_USB_UART','ESP_jack_casque','ESP_boutons','ESP_GPIO'))
    usb_over_dcdc=dc.YMin-max(comps[n][0].BoundBox.YMax for n in ('ESP_USB_UART','ESP_USB_POWER'))
    require(dc.XMax<eb.XMin and usb_over_dcdc>=5, 'ESP32 : convertisseur à gauche de la carte, prises micro-USB au moins 5 mm plus hautes que lui (fiche branchable par-dessus)')
    require(near(usb.XMin,eb.XMin-.5) and near(jack.XMax,eb.XMax+2.5) and keys.ZMax<eb.ZMin+8 and gpio.YMax<=eb.YMin+.01, 'ESP32 : composants vers la façade, micro-USB à gauche, jacks à droite, boutons en bas')
    warnings=[]
    if mitre_axis<1.5:
        warnings.append('Onglets : les deux vis de coin du haut de chaque panneau, quatre en tout, ont leur axe à %.2f mm du plan de l’onglet : elles entrent dans le joint collé, moitié dans le dessus, moitié dans le côté. Les perçages des panneaux JLCPCB sont figés. Coller et laisser sécher avant de percer les avant-trous, et serrer modérément : une vis forcée peut ouvrir l’onglet.'%mitre_axis)
    if b1_gap is not None and b1_gap<1:
        warnings.append('Bouton bleu B1 de la carte : l’enveloppe de son capuchon arrive à %.2f mm du dos de la façade, qui n’est plus percée devant lui. Retirer le capuchon bleu, sinon un écart de calage peut le maintenir appuyé ; le bouton de façade est câblé en parallèle.'%b1_gap)
    jack_gap=tuner.esp_jack_clearance(p)
    if jack_gap<35:
        warnings.append('ESP32 : %.1f mm entre le bout des jacks et la joue droite. Ordres de grandeur à mesurer sur les câbles : une fiche 3,5 mm coudée demande environ 12 mm, une fiche droite avec son départ de câble environ 35 mm.'%jack_gap)
    # Fixations relevées par l'utilisateur le 06/12/2026 : IRM-30, ampli, embase C8, convertisseur, porte-fusible.
    dos=doc.Dos.Shape
    def through(x, z, r, *shapes):
        """Un cylindre de rayon r, d'axe Y en (x, z), traverse le dos et les pièces données sans rencontrer de matière."""
        probe=Part.makeCylinder(r,40,App.Vector(x,p['y_dout']+8,z),App.Vector(0,-1,0))
        return all(probe.common(s).Volume<.001 for s in (dos,)+shapes)
    def pitches(pts):
        xs,zs=sorted({round(x,3) for x,z in pts}),sorted({round(z,3) for x,z in pts})
        return xs[-1]-xs[0],zs[-1]-zs[0]
    ih,ah,dh=tuner.irm_holes(p),tuner.amp_holes(p),tuner.dcdc_holes(p)
    require(len(ih)==4 and near(pitches(ih)[0],80) and near(pitches(ih)[1],23) and near(p['irm30_hole'],3.5), 'IRM-30 : quatre trous Ø3,5 aux entraxes 80 x 23 mm (plan fabricant confirmé par le relevé)')
    require(all(through(x,z,1.5,comps['IRM30_semelle'][0]) for x,z in ih), 'IRM-30 : perçages du dos et trous de la semelle alignés, passage M3')
    amp=comps['Ampli_PCB'][0]
    require(len(ah)==4 and near(pitches(ah)[0],29) and near(pitches(ah)[1],40) and near(p['amp_hole'],3.1), 'Ampli : quatre trous Ø3,1 aux entraxes 29 x 40 mm (relevé)')
    require(all(through(x,z,1.5,amp) for x,z in ah) and not any(through(x,z,1.6,amp) for x,z in ah), 'Ampli : perçages du dos et trous du PCB alignés, passage M3 sans jeu dans le PCB')
    require(all(near(comps['Entretoise_ampli%d'%i][0].BoundBox.Center.x,x) and near(comps['Entretoise_ampli%d'%i][0].BoundBox.Center.z,z) for i,(x,z) in enumerate(ah)), 'Ampli : entretoises sur les axes des perçages')
    amp_edge=min(p['amp_w']-p['amp_pitch_x'],p['amp_d']-p['amp_pitch_z'])/2-p['amp_hole']/2
    require(amp_edge>0, 'Ampli : les quatre trous tiennent dans le contour provisoire du PCB')
    if amp_edge<1.5:
        warnings.append('Ampli : avec l’entraxe relevé de 40 mm, il ne reste que %.2f mm de PCB entre un trou et le bord du contour provisoire %g x %g mm. Le contour du PCB reste à mesurer ; les perçages du dos n’en dépendent que par le centrage du motif.'%(amp_edge,p['amp_w'],p['amp_d']))
    bride=comps['C8_bride'][0]
    c8x=[p['c8_x']-p['c8_pitch']/2,p['c8_x']+p['c8_pitch']/2]
    require(near(p['c8_pitch'],28) and near(p['c8_hole'],2.5), 'C8 : deux trous de bride Ø2,5 à l’entraxe 28 mm (relevé)')
    require(all(through(x,p['c8_z'],1.2,bride) for x in c8x) and not any(through(x,p['c8_z'],1.5,bride) for x in c8x), 'C8 : perçages du dos et trous de la bride alignés, passage M2,5 ; une M3 ne passe pas dans la bride')
    require(all(comps['Vis_C8_%d'%i][0].common(bride).Volume<.001 and comps['Vis_C8_%d'%i][0].common(dos).Volume<.001 for i in (0,1)), 'C8 : vis M2,5 sans interférence avec la bride ni le dos')
    ears=comps['DCDC_pattes'][0]
    e_dc=pitches(dh)[1]
    require(near(p['dcdc_notch'],4) and near(p['dcdc_pitch_min'],52.5) and near(p['dcdc_pitch_max'],59), 'Convertisseur : encoches de 4 mm, entraxe utilisable de 52,5 à 59 mm (relevé)')
    require(len(dh)==2 and p['dcdc_pitch_min']+1<=e_dc<=p['dcdc_pitch_max']-1, 'Convertisseur : entraxe des perçages du dos dans la plage des encoches, au moins 1 mm de rattrapage de chaque côté')
    require(all(through(x,z,1.5,ears) for x,z in dh), 'Convertisseur : perçages du dos au droit des encoches, passage M3')
    xd,zd,wn=p['dcdc_x']+p['dcdc_w']/2,p['dcdc_z']+p['dcdc_l']/2,p['dcdc_notch']-.1
    for s in (-1,1):
        z0,z1=zd+s*p['dcdc_pitch_min']/2,zd+s*(p['dcdc_l']/2+1)
        channel=Part.makeBox(wn,10,abs(z1-z0),App.Vector(xd-wn/2,p['y_din']-8,min(z0,z1)))
        require(channel.common(ears).Volume<.001, 'Convertisseur : encoche ouverte au bout de la patte, côté %s'%('bas' if s<0 else 'haut'))
    fx,fz=p['fuse_x'],p['fuse_z']
    fr,fh=(p['fuse_d']+p['fuse_clear'])/2,(p['fuse_flat']+p['fuse_clear'])/2
    require(near(p['fuse_d'],12.7) and near(p['fuse_flat'],11), 'Porte-fusible : canon Ø12,7 à deux plats distants de 11 mm (relevé)')
    disc=Part.makeCylinder(fr-.02,p['t_d'],App.Vector(fx,p['y_din'],fz),App.Vector(0,1,0))
    band=lambda h: Part.makeBox(2*fr,p['t_d']+2,2*h,App.Vector(fx-fr,p['y_din']-1,fz-h))
    require(disc.common(band(fh-.02)).common(dos).Volume<.001, 'Porte-fusible : découpe du dos ouverte sur Ø%.1f entre les plats'%(2*fr))
    lobes=disc.cut(band(fh+.02))
    require(lobes.Volume>1 and near(lobes.common(dos).Volume,lobes.Volume), 'Porte-fusible : deux plats anti-rotation conservés dans le dos, distants de %.1f mm'%(2*fh))
    require(comps['Fusible_corps'][0].common(dos).Volume<.001, 'Porte-fusible : canon à deux plats sans interférence avec la découpe')
    fsk=doc.Esq_Decoupe_fusible
    require(len(fsk.Geometry)==4 and len(fsk.ExpressionEngine)==5 and doc.getObject('Porte_fusible').TypeId=='App::Part', 'Porte-fusible : découpe cotée par des expressions de Params (centre, Ø, plats)')
    require([len(doc.getObject(n).ExpressionEngine) for n in ('Esq_Fix_IRM','Esq_Fix_DCDC','Esq_Fix_ampli')]==[12,6,12] and not doc.getObject('Fix_modules'), 'Fixations IRM, convertisseur et ampli : perçages cotés par des expressions de Params')
    grille = comps['Grille_rebord_metal'][0].BoundBox
    require(grille.YMin >= f.YMax-.01, 'Grille : rebord métallique derrière la face intérieure de la façade')
    require(near(p['grille_cut'],71), 'Grille : ouverture de 71 mm confirmée par l’utilisateur')
    opening=Part.makeCylinder(35.49,5,App.Vector(p['spk_x'],p['rec']-1,p['spk_z']),App.Vector(0,1,0))
    require(opening.common(doc.Facade.Shape).Volume < .001, 'Grille : découpe Ø71 traversante dans la façade sauvegardée')
    # Le rebord reste derrière la façade ; le bombé de la maille traverse la découpe. Avec un panneau de 1,6 mm
    # et une flèche estimée de 2,5 mm, il affleure à 0,1 mm près : signalé, refusé au-delà de 1 mm.
    proud=f.YMin-comps['Grille_maille_indicative'][0].BoundBox.YMin
    require(proud<=1, 'Grille : aucune collerette devant la façade, bombé de la maille affleurant (1 mm de dépassement au plus)')
    if proud>.01:
        warnings.append('Grille : le bombé de la maille dépasse de %.1f mm devant la façade de %g mm. Sa flèche de %g mm est une estimation, à mesurer sur la pièce.'%(proud,p['t_d'],p['grille_dome']))
    require(grille.XMin > f.XMin and grille.XMax < f.XMax and grille.ZMin > f.ZMin and grille.ZMax < f.ZMax, 'Grille : enveloppe contenue dans le contour de la façade')
    # Évent bass-reflex Xuniu « 3-5 pouces » 35 x 80 mm : perçage du dos, tube, dégagements, charge.
    tube=comps['Event_tube'][0]
    tb=tube.BoundBox
    px,pz,bore=p['port_x'],p['port_z'],p['port_bore']
    require(near(p['port_hole'],35) and near(p['port_len'],80) and near(p['port_flange_d'],44) and near(p['port_tail_d'],33), 'Évent : perçage Ø35, longueur 80, collerette Ø44 et queue Ø33 de l’annonce Xuniu « 3-5 pouces »')
    require(through(px,pz,p['port_hole']/2-.02) and not through(px,pz,p['port_hole']/2+.3), 'Évent : perçage du dos traversant, au Ø de Params, sur l’axe de Params')
    require(len(doc.Esq_Event.Geometry)==1 and len(doc.Esq_Event.ExpressionEngine)==3, 'Évent : perçage coté par des expressions de Params (centre et Ø)')
    require(not doc.getObject('Ouies') and not doc.getObject('Esq_Ouies'), 'Dos : ouïes supprimées, l’évent est la seule ouverture acoustique voulue')
    require(near(tb.YMax,p['y_dout']+p['port_flange_t']) and near(tb.YMin,p['port_tip']) and near(tb.XLength,p['port_flange_d']) and near(tb.Center.x,px) and near(tb.Center.z,pz), 'Évent : collerette contre la face extérieure du dos, tube sur l’axe du perçage')
    require(p['port_flange_d']>=p['port_hole']+4 and p['port_tail_d']<p['port_hole'] and bore<p['port_tail_d'] and tube.common(dos).Volume<.001, 'Évent : la collerette recouvre le perçage, la queue y passe sans interférence avec le dos')
    # Jeux mesurés sur la partie du tube qui est dans le coffret : la collerette reste dehors, derrière le dos.
    tube_in=tube.common(inner)
    def gap(*prefixes):
        return min(tube_in.distToShape(s)[0] for n,(s,_,_) in comps.items() if n.startswith(prefixes))
    jeux={'facade':tube_in.distToShape(doc.Facade.Shape)[0], 'aimant_hp':gap('HP_aimant','HP_culasse'), 'planche_bas':tube_in.distToShape(doc.Dessous.Shape)[0],
          'ampli':gap('Ampli_','Entretoise_ampli'), 'alimentation':gap('IRM30_')}
    require(jeux['facade']>=bore, 'Évent : au moins un diamètre intérieur entre le bout du tube et la façade')
    require(jeux['aimant_hp']>=1 and jeux['planche_bas']>=2, 'Évent : le tube passe à côté de l’aimant du HP (1 mm mini) et au-dessus de la planche du bas (2 mm mini)')
    require(jeux['ampli']>=5 and jeux['alimentation']>=5, 'Évent : 5 mm mini avec l’ampli et l’alimentation')
    def blocked(start,direction):
        """Part du volume occupée, sur un diamètre intérieur devant une embouchure du tube."""
        probe=Part.makeCylinder(bore/2,bore,App.Vector(px,start,pz),App.Vector(0,direction,0))
        solids=[s for n,(s,_,_) in comps.items() if n!='Event_tube' and s.BoundBox.intersect(probe.BoundBox)]+[b.Shape for b in bodies]
        return sum(probe.common(s).Volume for s in solids)/probe.Volume
    bouche={'interieure':blocked(p['port_tip'],-1),'exterieure':blocked(tb.YMax,1)}
    require(max(bouche.values())<.05, 'Évent : les deux embouchures sont dégagées sur un diamètre (moins de 5 % du volume occupé)')
    # Volume de charge : parallélépipède intérieur moins les solides qui s'y trouvent et l'air du tube.
    def inside(s):
        if not s.BoundBox.intersect(inner.BoundBox):
            return 0.
        return s.Volume if inner.BoundBox.isInside(s.BoundBox) else s.common(inner).Volume
    occupied={}
    for n,(s,_,k) in comps.items():
        occupied[k]=occupied.get(k,0.)+inside(s)
    if p.get('t_bh',0):      # surépaisseur de la planche du bas au-dessus de t_b (moins ses saignées)
        occupied['Dessous']=inside(doc.Dessous.Shape)
    v_net=(inner.Volume-sum(occupied.values())-math.pi*bore**2/4*(p['y_din']-p['port_tip']))/1e6
    accord=port_tuning(v_net,bore,p['port_len'])
    require(2<v_net<inner.Volume/1e6, 'Évent : volume de charge net estimé entre 2 L et le volume brut')
    if jeux['aimant_hp']<3:
        warnings.append('Évent : le tube passe à %.1f mm de l’aimant du HP sur ses %.1f derniers mm. Si la queue dépasse Ø%g ou si le HP est décentré dans sa découpe, recouper le tube de %.0f mm : il s’arrête alors derrière l’aimant.'%(jeux['aimant_hp'],p['mag_back']-p['port_tip'],p['port_tail_d'],math.ceil(p['mag_back']-p['port_tip']+1.5)))
    warnings.append('Évent : Ø intérieur de %g mm estimé, absent de l’annonce. Accord calculé %.0f Hz pour %.2f L nets ; il irait de %.0f Hz (Ø27) à %.0f Hz (Ø31). Mesurer la pièce avant de la recouper.'%(bore,accord,v_net,port_tuning(v_net,27,p['port_len']),port_tuning(v_net,31,p['port_len'])))
    errors.extend(tuner.check(bodies, comps))
    metrics={'largeur_mm':p['larg'], 'profondeur_mm':p['Dw'], 'hauteur_mm':p['haut']+p.get('t_bs',0),
             'volume_interieur_brut_l':(p['larg']-2*p['t_w'])*(p['haut']-p['t_w']-p['t_b'])*(p['Dw']-2*(p['rec']+p['t_d']))/1e6,
             'ecart_ESP_IRM_en_hauteur_mm':eb.ZMin-irm.ZMax, 'entretoises_ESP32_mm':p['esp_standoff'],
             'ecart_convertisseur_ESP32_mm':eb.XMin-dc.XMax, 'prises_USB_ESP32_au_dessus_du_convertisseur_mm':usb_over_dcdc,
             'ecarts_mini_entre_emprises_du_dos_mm':{k:round(v,2) for k,v in sorted(spacings.items(),key=lambda kv:kv[1])[:6]},
             'ecart_DAB_ampli_vertical_mm':dab_amp_gap,
             'ecart_DCDC_antenne_vertical_mm':ant.ZMin-dc.ZMax, 'distance_DCDC_antenne_3D_mm':wifi_gap,
             'ecart_12V_5V_vertical_mm':dc.ZMin-irm.ZMax, 'profondeur_feuillure_mm':p['rec']+p['t_d'],
             'rayon_decoupe_ecran_mm':p['win_r'],
             'percages_ecran_facade_xz_mm':[[round(x,3),round(z,3)] for x,z in m3_front[:4]],
             'percages_ESP32_dos_xz_mm':[[round(x,2),round(z,2)] for x,z in eh],
             'percages_IRM_dos_xz_mm':[[round(x,3),round(z,3)] for x,z in ih],
             'percages_convertisseur_dos_xz_mm':[[round(x,3),round(z,3)] for x,z in dh],
             'percages_ampli_dos_xz_mm':[[round(x,3),round(z,3)] for x,z in ah],
             'percages_C8_dos_xz_mm':[[round(x,3),p['c8_z']] for x in c8x],
             'decoupe_porte_fusible_mm':{'x':fx,'z':fz,'diametre':2*fr,'entre_plats':2*fh},
             'entraxe_convertisseur_mm':e_dc,'marge_trou_ampli_bord_pcb_mm':amp_edge,
             'degagement_jacks_ESP32_joue_droite_mm':jack_gap,
             'vis_panneaux_xz_mm':[[round(x,3),round(z,3)] for x,z in ps],
             'vis_panneaux_planche':hosts, 'vis_panneaux_longueur_mm':p['panel_screw'], 'vis_panneaux_prise_dans_le_bois_mm':grip, 'bois_entre_vis_de_panneau_et_joint_mm':round(joint_gap,2), 'axe_des_vis_de_coin_du_haut_au_plan_de_l_onglet_mm':round(mitre_axis,3),
             'bouton_facade':{'percage_mm':{'x':round(bx,3),'z':round(bz,3),'diametre':p['pb_hole']},'tete_au_verre_mm':round(head_gap,2),
                              'profondeur_derriere_la_facade_mm':button_len,'libre_derriere_les_broches_mm':round(button_free,1),
                              'capuchon_B1_au_dos_de_la_facade_mm':None if b1_gap is None else round(b1_gap,2)},
             'pieds_xy_mm':[[round(x,3),round(y,3)] for x,y in tuner.foot_positions(p)],
             'vis_pied_dans_le_bois_mm':p['foot_screw']-p['foot_seat'], 'hauteur_avec_pieds_mm':p['haut']+p.get('t_bs',0)+p['foot_h'],
             'event':{'percage_dos_mm':{'x':px,'z':pz,'diametre':p['port_hole']},
                      'longueur_tube_mm':p['port_len'],'bout_interieur_y_mm':p['port_tip'],'longueur_dans_le_coffret_mm':p['y_din']-p['port_tip'],
                      'jeux_mm':{k:round(v,2) for k,v in jeux.items()},
                      'occupation_devant_embouchures':{k:round(v,4) for k,v in bouche.items()},
                      'volume_occupe_par_ensemble_cm3':{k:round(v/1e3,1) for k,v in sorted(occupied.items()) if v>50},
                      'volume_net_estime_l':round(v_net,3),'diametre_interieur_suppose_mm':bore,
                      'accord_helmholtz_hz':round(accord,1)}}
    return {'checks_passed': len(checks), 'checks': checks, 'errors': errors, 'avertissements': warnings, 'mesures':metrics,
            'scope': 'Volumes présents, interfaces et source CAO. Ne valide ni CEM, ni isolation électrique, ni dimensions manquantes.'}
