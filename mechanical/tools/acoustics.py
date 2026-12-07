"""Preliminary small-signal comparison for the user-confirmed FRS 8, 8 ohms.

No enclosure losses, leakage, room/baffle gain, voice-coil inductance, cone breakup,
excursion or port turbulence model. Results are not a manufacturing prescription.
Run with Python 3; no third-party packages required.
"""
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DRIVERS = {
    'FRS 8 – 8 ohms': {'fs_hz': 120, 'qts': 1.04, 'vas_l': .9,
        'source': 'https://www.visaton.de/en/products/drivers/fullrange-systems/frs-8-8-ohm'},
}


def closed_response(f, driver, volume_l):
    s = 1j*f/driver['fs_hz']
    alpha = driver['vas_l']/volume_l
    return s*s/(s*s+s/driver['qts']+1+alpha)


def vented_response(f, driver, volume_l, tuning_hz):
    # Normalised fourth-order transfer function, ideal lossless box/port.
    s, h = 1j*f/driver['fs_hz'], tuning_hz/driver['fs_hz']
    a, q = driver['vas_l']/volume_l, driver['qts']
    return s**4/(s**4+s**3/q+(1+a+h*h)*s*s+h*h*s/q+h*h)


def port_length(volume_l, tuning_hz, diameter_mm, correction=.73):
    # SI Helmholtz equation. One flanged and one free end, approximate correction.
    diameter=diameter_mm/1000
    effective=343**2*math.pi*diameter**2/4/((2*math.pi*tuning_hz)**2*volume_l/1000)
    return (effective-correction*diameter)*1000


def port_tuning(volume_l, diameter_mm, length_mm, correction=.73):
    # Inverse of port_length: Helmholtz frequency of a given duct, same end correction.
    diameter, length = diameter_mm/1000, length_mm/1000
    return 343/(2*math.pi)*math.sqrt(math.pi*diameter**2/4/(volume_l/1000*(length+correction*diameter)))


def main():
    rows=[]
    for name,d in DRIVERS.items():
        for vb in (.8,1,2.5):
            factor=math.sqrt(1+d['vas_l']/vb)
            fc,qtc=d['fs_hz']*factor,d['qts']*factor
            b=2-1/qtc**2
            f3=fc*math.sqrt((-b+math.sqrt(b*b+4))/2)
            for kind,fb in (('clos',0),('bass-reflex idéal',90),('bass-reflex idéal',110)):
                response=lambda f: closed_response(f,d,vb) if not fb else vented_response(f,d,vb,fb)
                samples=[(20*(1000/20)**(i/2000),i) for i in range(2001)]
                curve=[(f,20*math.log10(abs(response(f)))) for f,_ in samples]
                peak=max(curve,key=lambda x:x[1])
                row={'hp':name,'charge':kind,'volume_net_l':vb,'accord_hz':fb or None,
                     'pic_db':round(peak[1],2),'pic_hz':round(peak[0],1),
                     'gain_100_hz_db':round(20*math.log10(abs(response(100))),2)}
                if not fb: row.update(fc_hz=round(fc,1),qtc=round(qtc,3),f3_hz=round(f3,1))
                rows.append(row)
        # Physical limiting cases: high frequency tends to unity; Fb=0 reduces to closed.
        assert abs(abs(closed_response(1e8,d,1))-1)<1e-6
        assert abs(abs(vented_response(1e8,d,1,110))-1)<1e-6
        for f in (30,100,300):
            assert abs(vented_response(f,d,1,0)-closed_response(f,d,1))<1e-10
    # Évent modélisé sur le dos : volume net et cotes lus dans le contrôle de la CAO (cad.py audit).
    modele=None
    validation=ROOT/'validation.json'
    event=json.loads(validation.read_text()).get('mesures',{}).get('event') if validation.exists() else None
    if event:
        d=DRIVERS['FRS 8 – 8 ohms']
        vb,dia,length=event['volume_net_estime_l'],event['diametre_interieur_suppose_mm'],event['longueur_tube_mm']
        fb=port_tuning(vb,dia,length)
        vented=lambda f: vented_response(f,d,vb,fb)
        closed=lambda f: closed_response(f,d,vb)
        level=lambda response,f: round(20*math.log10(abs(response(f))),2)
        freqs=[20*(1000/20)**(i/2000) for i in range(2001)]
        peak,peak_closed=max(freqs,key=lambda f: abs(vented(f))),max(freqs,key=lambda f: abs(closed(f)))
        modele={'reference':'Xuniu « 3-5 pouces » 35 x 80 mm, Amazon B07NY1P2GY, lot de 2',
                'volume_net_l':vb,'source_volume':'validation.json, mesures.event : volume intérieur moins les solides de la CAO et l’air du tube',
                'longueur_mm':length,'diametre_interieur_mm':dia,'statut_diametre':'estimé, absent de l’annonce',
                'accord_hz':round(fb,1),
                'accord_selon_diametre_hz':{str(x):round(port_tuning(vb,x,length),1) for x in (27,28,29,30,31)},
                'accord_selon_longueur_hz':{str(x):round(port_tuning(vb,dia,x),1) for x in (70,75,80,85,90)},
                'bass_reflex_ideal':{'pic_db':level(vented,peak),'pic_hz':round(peak,1),'gain_100_hz_db':level(vented,100),'gain_80_hz_db':level(vented,80)},
                'clos_meme_volume':{'pic_db':level(closed,peak_closed),'pic_hz':round(peak_closed,1),'gain_100_hz_db':level(closed,100),'gain_80_hz_db':level(closed,80)}}
    ports=[{'volume_net_l':v,'accord_hz':f,'diametre_interieur_mm':d,
            'longueur_physique_mm':round(port_length(v,f,d),1)}
           for v in (.8,1) for f in (90,100,110) for d in (20,25)]
    result={'date':'2026-12-06','impedance_confirmee_ohm':8,'source_impedance':'Utilisateur, 13 novembre 2026','parametres_fabricant':DRIVERS,
            'hypotheses':['Volumes nets hypothétiques, distincts du volume intérieur brut de la CAO.',
                          'Modèle linéaire idéal ; pertes, fuites, diffraction et pièce ignorées.',
                          'Évent : c=343 m/s, correction totale de longueur 0,73 D, à ajuster par mesure.',
                          'Depuis le 6 décembre 2026 le coffret entier est la charge : ouïes supprimées, évent sur le dos. L’accord suppose des panneaux et des traversées étanches.',
                          'Bruit d’air, puissance, excursion sous l’accord et filtre passe-haut non couverts par ce modèle idéal.'],
            'sources_methode':['https://phys.unsw.edu.au/jw/Helmholtz.html',
                              'https://euphonics.org/4-2-1-the-helmholtz-resonator/'],
            'comparaison':rows,'exemples_events':ports,'event_modelise':modele}
    (ROOT/'etude_acoustique.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n')
    for row in rows:
        if row['volume_net_l']==1: print(row)
    print('Évents pour 1 L :',*[r for r in ports if r['volume_net_l']==1],sep='\n')
    print('Évent modélisé :',modele)


if __name__=='__main__':main()
