#!/usr/bin/env python3
"""Égaliseur du haut-parleur : du coffret aux filtres.

Calcule la réponse du Visaton FRS 8 (8 ohms) dans le coffret fabriqué (version basse, évent sur le
dos), en déduit la correction du préréglage « Normal », évalue chaque préréglage (réponse obtenue,
course de la membrane à pleine puissance) et écrit la table lue par le micrologiciel :

    python3 tools/egalisation.py            # étude à l'écran
    python3 tools/egalisation.py --ecrire   # régénère firmware/App/audio/eq_presets.h
    python3 tools/egalisation.py --ajuster  # recherche le creux qui aplatit la bosse du coffret

Modèle à constantes localisées (petits signaux) : moteur et équipage mobile de la fiche Visaton,
volume net et tube lus dans le contrôle de la CAO (mechanical/variante_compacte/validation.json),
pertes du coffret et de l'évent prises à des valeurs courantes. Rien n'a été mesuré : le diamètre
intérieur du tube (30 mm) est une estimation, l'étanchéité des panneaux une hypothèse. Le tableau
de sensibilité dit ce que ces deux inconnues changent.

Aucune bibliothèque tierce.
"""
import cmath
import json
import math
import sys
from pathlib import Path

RACINE = Path(__file__).resolve().parents[1]
RHO, C = 1.184, 343.0            # air à 25 °C

# --- Visaton FRS 8, 8 ohms (art. 2004), fiche du fabricant -----------------------------------
RE = 7.2          # ohms
BL = 3.2          # T·m
MMS = 2.5e-3      # kg
FS = 120.0        # Hz
QMS = 4.85
SD = 31e-4        # m²
XMECH = 2.5e-3    # m, butée de la membrane
CMS = 1 / ((2 * math.pi * FS) ** 2 * MMS)
RMS = 2 * math.pi * FS * MMS / QMS

# --- Coffret ---------------------------------------------------------------------------------
def coffret():
    """Volume net (m³), diamètre intérieur et longueur du tube (m), lus dans le contrôle de la CAO."""
    v = json.loads((RACINE / 'mechanical/variante_compacte/validation.json').read_text())
    e = v['mesures']['event']
    return e['volume_net_estime_l'] / 1000, e['diametre_interieur_suppose_mm'] / 1000, e['longueur_tube_mm'] / 1000

VB, DP, LP = coffret()
QL, QP = 7.0, 40.0               # fuites du coffret, pertes du tube : valeurs courantes
U_CRETE = 10.0                   # V crête aux bornes du haut-parleur : ampli en pont sous 12 V


def systeme(f, dp=DP, ql=QL, qp=QP, vb=VB, volt=1.0):
    """Réponse acoustique normalisée (1 = palier du médium), course de la membrane (m), accord (Hz)."""
    s = 2j * math.pi * f
    cab = vb / (RHO * C * C)
    mapp = RHO * (LP + 0.73 * dp) / (math.pi * dp * dp / 4)     # masse d'air du tube, bouts compris
    wb = 1 / math.sqrt(mapp * cab)
    y = 1 / (wb * mapp / qp + s * mapp) + wb * cab / ql          # évent et fuites
    zab = 1 / (s * cab + y)                                      # charge vue par l'arrière de la membrane
    zm = s * MMS + RMS + 1 / (s * CMS) + SD * SD * zab
    i = volt / (RE + BL * BL / zm)       # inductance de la bobine laissée de côté : elle n'agit qu'au-delà du grave
    v = BL * i / zm
    debit = s * cab * SD * v * zab                               # membrane + évent + fuites
    return s * debit * RE * MMS / (SD * BL * volt), v / s, wb / (2 * math.pi)


def db(z):
    return 20 * math.log10(abs(z))


# --- Filtres (mêmes formules que firmware/App/audio/eq.c) ------------------------------------
def biquad(kind, f0, q, gain, fs):
    a_ = 10 ** (gain / 40)
    w0 = 2 * math.pi * f0 / fs
    al, c = math.sin(w0) / (2 * q), math.cos(w0)
    if kind == 'HP':
        b, a = [(1 + c) / 2, -(1 + c), (1 + c) / 2], [1 + al, -2 * c, 1 - al]
    elif kind == 'PK':
        b, a = [1 + al * a_, -2 * c, 1 - al * a_], [1 + al / a_, -2 * c, 1 - al / a_]
    else:
        r = 2 * math.sqrt(a_) * al
        if kind == 'LS':
            b = [a_ * ((a_ + 1) - (a_ - 1) * c + r), 2 * a_ * ((a_ - 1) - (a_ + 1) * c), a_ * ((a_ + 1) - (a_ - 1) * c - r)]
            a = [(a_ + 1) + (a_ - 1) * c + r, -2 * ((a_ - 1) + (a_ + 1) * c), (a_ + 1) + (a_ - 1) * c - r]
        else:   # HS
            b = [a_ * ((a_ + 1) + (a_ - 1) * c + r), -2 * a_ * ((a_ - 1) + (a_ + 1) * c), a_ * ((a_ + 1) + (a_ - 1) * c - r)]
            a = [(a_ + 1) - (a_ - 1) * c + r, 2 * ((a_ - 1) - (a_ + 1) * c), (a_ + 1) - (a_ - 1) * c - r]
    return [x / a[0] for x in b], [x / a[0] for x in a]


def gain_db(filtres, f, fs=48000.0):
    z = cmath.exp(-2j * math.pi * f / fs)
    g = 0.0
    for kind, f0, q, gdb in filtres:
        b, a = biquad(kind, f0, q, gdb, fs)
        g += db((b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z))
    return g


# --- Préréglages -----------------------------------------------------------------------------
# (type, fréquence en Hz, Q, gain en dB). Quatre filtres au plus ; « Graves », « Aigus » et la
# compensation à bas volume s'y ajoutent dans le micrologiciel (deux plateaux, eq.c).
PRESETS = [
    ('EQ_NORMAL', 'Normal', 'Corrige la résonance du coffret et protège le haut-parleur.',
     [('HP', 88, 0.71, 0), ('PK', 175, 1.5, -5.0)]),
    ('EQ_BASS', 'Basses +', 'Grave renforcé de 100 à 250 Hz, là où le coffret en donne.',
     [('HP', 94, 0.71, 0), ('PK', 175, 1.5, -1.0), ('PK', 130, 1.2, 3.5)]),
    ('EQ_VOICE', 'Voix', 'Paroles plus nettes : grave allégé, présence relevée.',
     [('HP', 120, 0.71, 0), ('PK', 175, 1.5, -6.5), ('PK', 2800, 0.8, 3.0)]),
    ('EQ_MUSIC', 'Musique', 'Grave un peu plus plein, aigu plus aéré.',
     [('HP', 88, 0.71, 0), ('PK', 175, 1.5, -3.5), ('HS', 7000, 0.71, 2.5)]),
    ('EQ_NIGHT', 'Nuit', 'Grave et aigu adoucis, pour écouter bas sans gêner.',
     [('HP', 100, 0.71, 0), ('PK', 175, 1.5, -6.5), ('LS', 250, 0.71, -3.0), ('HS', 5000, 0.71, -3.0)]),
    ('EQ_FLAT', 'Sans correction', "Aucun filtre : le son d'avant la version 0.6.",
     []),
]
# Réglages de l'utilisateur, ajoutés à tout préréglage. « Graves » est une cloche étroite et non un
# plateau : un plateau relèverait aussi ce que le passe-haut retire pour protéger la membrane.
GRAVES = ('PK', 170, 1.2)        # −6 à +6 dB
AIGUS = ('HS', 5000, 0.71)       # −6 à +6 dB
LOUDNESS_MAX = (6.0, 3.0)        # à très bas volume : graves, aigus (dB)
FREQS = (50, 60, 70, 80, 90, 100, 120, 150, 175, 200, 250, 300, 400, 500, 1000, 3000, 8000)


def etude():
    print('FRS 8 : Cms %.2e m/N, Rms %.2f kg/s, Vas %.2f L, Qes %.2f (fiche : 0,9 L et 1,32)'
          % (CMS, RMS, RHO * C * C * SD * SD * CMS * 1e3, 2 * math.pi * FS * MMS * RE / BL ** 2))
    print('Coffret : %.2f L nets, tube Ø%.0f × %.0f mm, accord %.1f Hz' % (VB * 1e3, DP * 1e3, LP * 1e3, systeme(100)[2]))
    grille = [20 * (1000 / 20) ** (k / 800) for k in range(801)]
    courbe = [(f, db(systeme(f)[0])) for f in grille]
    pic = max(courbe, key=lambda t: t[1])
    f3 = next(f for f, g in courbe if g >= -3)
    print('Sans correction : bosse de %+.1f dB à %.0f Hz, −3 dB à %.0f Hz' % (pic[1], pic[0], f3))
    print()
    print('Réponse du poste (dB, 0 = médium), coffret et filtres compris :')
    print('%-16s' % 'Hz' + ''.join('%6d' % f for f in FREQS))
    for _, nom, _, filtres in PRESETS:
        print('%-16s' % nom + ''.join('%+6.1f' % (db(systeme(f)[0]) + gain_db(filtres, f)) for f in FREQS))
    print()
    print('Course de la membrane (mm crête) pour un son pur à pleine puissance (%.0f V crête), butée à %.1f mm :'
          % (U_CRETE, XMECH * 1e3))
    fx = (40, 50, 60, 70, 80, 90, 100, 120, 150, 200)
    print('%-16s' % 'Hz' + ''.join('%6d' % f for f in fx) + '   maximum')
    for _, nom, _, filtres in PRESETS:
        # le limiteur du poste ne laisse jamais sortir plus que la pleine échelle : un filtre qui
        # relève une fréquence n'y augmente donc pas la course, un filtre qui l'abaisse la réduit
        x = lambda f: abs(systeme(f, volt=U_CRETE)[1]) * 1e3 * min(1.0, 10 ** (gain_db(filtres, f) / 20))
        pire = max(x(f) for f in grille)
        print('%-16s' % nom + ''.join('%6.2f' % x(f) for f in fx) + '   %.2f%s' % (pire, '  (dépasse la butée)' if pire > XMECH * 1e3 else ''))
    pires = (('Normal, graves +6', PRESETS[0][3] + [GRAVES + (6,)]),
             ('Basses +, graves +6', PRESETS[1][3] + [GRAVES + (6,)]),
             ('Normal, bas volume', PRESETS[0][3] + [GRAVES + (LOUDNESS_MAX[0],)]))
    for nom, filtres in pires:
        x = lambda f: abs(systeme(f, volt=U_CRETE)[1]) * 1e3 * min(1.0, 10 ** (gain_db(filtres, f) / 20))
        pire = max(x(f) for f in grille)
        print('%-20s' % nom + ' maximum %.2f mm%s' % (pire, '  (dépasse la butée)' if pire > XMECH * 1e3 else ''))
    print()
    print('Sensibilité du préréglage « Normal » aux deux inconnues (réponse de 110 à 700 Hz) :')
    normal = PRESETS[0][3]
    bande = [110 * (700 / 110) ** (k / 60) for k in range(61)]
    for dp in (0.027, 0.030, 0.031):
        for ql, qp in ((7, 40), (3, 15)):
            r = [db(systeme(f, dp=dp, ql=ql, qp=qp)[0]) + gain_db(normal, f) for f in bande]
            print('  tube Ø%.0f mm, coffret %s : accord %.0f Hz, de %+.1f à %+.1f dB'
                  % (dp * 1e3, 'étanche' if ql == 7 else 'qui fuit', systeme(100, dp=dp)[2], min(r), max(r)))


def ajuster():
    """Creux qui aplatit au mieux la bosse, derrière le passe-haut de protection."""
    bande = [110 * (700 / 110) ** (k / 60) for k in range(61)]
    brut = {f: db(systeme(f)[0]) + gain_db([PRESETS[0][3][0]], f) for f in bande}
    meilleur = None
    for f0 in range(140, 231, 5):
        for q10 in range(5, 21):
            for g10 in range(-80, -29, 2):
                e = max(abs(brut[f] + gain_db([('PK', f0, q10 / 10, g10 / 10)], f)) for f in bande)
                if meilleur is None or e < meilleur[0]:
                    meilleur = (e, f0, q10 / 10, g10 / 10)
    print('Réponse plate à ±%.1f dB de 110 à 700 Hz avec un creux de %.1f dB à %d Hz, Q %.1f'
          % (meilleur[0], meilleur[3], meilleur[1], meilleur[2]))
    print('« Normal » en garde 5,0 dB : il reste environ 1 dB de rondeur, et une marge si le coffret fuit.')


def ecrire():
    kinds = {'HP': 'EQ_HP', 'PK': 'EQ_PK', 'LS': 'EQ_LS', 'HS': 'EQ_HS'}
    c = lambda x: repr(float(x)) + 'f'          # constante flottante du C
    out = ['/* Préréglages de l\'égaliseur. Fichier généré par tools/egalisation.py --ecrire : ne pas le modifier',
           ' * à la main, changer la table PRESETS du script. */',
           '#ifndef EQ_PRESETS_H', '#define EQ_PRESETS_H', '',
           'enum { ' + ', '.join(p[0] for p in PRESETS) + ', EQ_PRESET_COUNT };', '',
           'static const eq_preset_t eq_presets[EQ_PRESET_COUNT] = {']
    for _, nom, aide, filtres in PRESETS:
        assert len(filtres) <= 4
        f = ', '.join('{%s, %s, %s, %s}' % (kinds[k], c(f0), c(q), c(g)) for k, f0, q, g in filtres)
        out.append('    {"%s",' % nom.replace('"', '\\"'))
        out.append('     "%s",' % aide.replace('"', '\\"'))
        out.append('     %d, {%s}},' % (len(filtres), f or '{EQ_NONE, 0, 0, 0}'))
    out += ['};', '',
            '/* Réglages de l\'utilisateur, ajoutés à tout préréglage */',
            '#define EQ_BASS_HZ ' + c(GRAVES[1]), '#define EQ_BASS_Q ' + c(GRAVES[2]),
            '#define EQ_TREBLE_HZ ' + c(AIGUS[1]), '#define EQ_TREBLE_Q ' + c(AIGUS[2]),
            '#define EQ_LOUD_BASS_DB ' + c(LOUDNESS_MAX[0]), '#define EQ_LOUD_TREBLE_DB ' + c(LOUDNESS_MAX[1]),
            '', '#endif', '']
    cible = RACINE / 'firmware/App/audio/eq_presets.h'
    cible.write_text('\n'.join(out), encoding='utf-8')
    print('écrit :', cible.relative_to(RACINE))


if __name__ == '__main__':
    if '--ecrire' in sys.argv:
        ecrire()
    elif '--ajuster' in sys.argv:
        ajuster()
    else:
        etude()
