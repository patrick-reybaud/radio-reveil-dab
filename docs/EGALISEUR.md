# Égaliseur du haut-parleur

Radio 0.6.0, 18 décembre 2026. Réglages → Son → « Égaliseur ».

**Tout ce qui suit est calculé.** Aucune réponse n'a été mesurée : ni micro, ni carte branchée ce
jour-là. Le préréglage « Sans correction » rend le son de la version 0.5.0 pour comparer à l'oreille,
et « Graves » et « Aigus » permettent de rattraper un écart du modèle.

## Ce que le calcul dit du poste

Le haut-parleur est un Visaton FRS 8 de 8 Ω (fiche du fabricant : fs 120 Hz, Qts 1,04, Vas 0,9 L,
Bl 3,2 T·m, masse mobile 2,5 g, surface 31 cm², butée à ±2,5 mm). Il est monté dans le coffret
fabriqué : 2,09 L nets, évent de 80 mm au dos, diamètre intérieur supposé de 30 mm, accordé à 99 Hz
(`mechanical/variante_compacte/validation.json`).

`tools/egalisation.py` en fait un modèle à constantes localisées : moteur, équipage mobile, volume
d'air, masse d'air du tube, pertes courantes (fuites QL = 7, tube QP = 40). Il en sort trois faits.

1. **Une bosse de +6 dB vers 160 Hz**, large d'une octave et demie (+3,7 dB à 120 Hz, +5 dB à
   200 Hz, +2,4 dB à 300 Hz). C'est la signature d'un haut-parleur à Qts élevé dans un petit volume :
   un grave « de boîte », qui épaissit les voix d'homme. Un mur derrière le poste l'accentue encore.
2. **Rien sous 75 Hz** : −3 dB à 77 Hz, −14 dB à 60 Hz. Aucun filtre n'y changera rien.
3. **Sous l'accord, la membrane n'est plus tenue.** À pleine puissance (ampli en pont sous 12 V,
   10 V crête), un son pur de 70 Hz la ferait débattre de 4,4 mm pour une butée à 2,5 mm. Ces
   fréquences ne s'entendent presque pas mais font travailler le haut-parleur et l'ampli.

Au-dessus de 300 Hz le coffret ne joue plus. La courbe de la fiche (baffle normalisé) est plate à
±2 dB de 150 Hz à 10 kHz, avec une légère montée de 2 à 8 kHz que l'écoute hors de l'axe, celle d'un
poste posé sur un plan de travail, compense : l'aigu n'est pas corrigé.

## La correction « Normal »

- **Passe-haut à 88 Hz** (second ordre, Q 0,71) : il retire ce que le coffret ne rend pas et ramène
  la course calculée à 2,25 mm au pire, sous la butée.
- **Creux de 5 dB à 175 Hz** (Q 1,5). `egalisation.py --ajuster` trouve qu'un creux de 6,4 dB rend la
  réponse plate à ±0,8 dB de 110 à 700 Hz ; le préréglage en garde 5, ce qui laisse 1 dB de rondeur
  et une marge si le coffret fuit plus que supposé.

Réponse calculée du poste, coffret et filtres compris (dB, 0 = médium) :

| Hz | 60 | 80 | 100 | 120 | 150 | 175 | 200 | 300 | 500 | 1 k | 3 k | 8 k |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Sans correction | −14,3 | −1,9 | +1,4 | +3,7 | +6,1 | +6,0 | +5,1 | +2,4 | +0,8 | +0,2 | 0 | 0 |
| **Normal** | −22,1 | −6,5 | −1,8 | +0,5 | +1,5 | +0,8 | +0,7 | +1,0 | +0,5 | +0,1 | 0 | 0 |
| Basses + | −22,1 | −5,2 | +1,2 | +5,3 | +7,8 | +7,0 | +5,7 | +2,7 | +1,0 | +0,2 | 0 | 0 |
| Voix | −27,0 | −10,6 | −5,0 | −2,0 | −0,6 | −1,3 | −0,9 | +0,6 | +0,5 | +0,7 | +3,0 | +0,5 |
| Musique | −22,0 | −6,3 | −1,4 | +1,2 | +2,8 | +2,3 | +2,0 | +1,4 | +0,6 | +0,2 | +0,1 | +1,6 |
| Nuit | −27,1 | −11,1 | −6,1 | −3,6 | −2,6 | −3,3 | −2,8 | −0,4 | +0,2 | +0,1 | −0,3 | −2,7 |

## Les préréglages

| Préréglage | Filtres | Pour |
|---|---|---|
| **Normal** | passe-haut 88 Hz ; −5 dB à 175 Hz | l'écoute de tous les jours |
| **Basses +** | passe-haut 94 Hz ; −1 dB à 175 Hz ; +3,5 dB à 130 Hz | un grave plein : la bosse du coffret est gardée et élargie vers le bas, là où le haut-parleur peut encore suivre |
| **Voix** | passe-haut 120 Hz ; −6,5 dB à 175 Hz ; +3 dB à 2,8 kHz | les paroles : grave allégé, présence relevée |
| **Musique** | passe-haut 88 Hz ; −3,5 dB à 175 Hz ; +2,5 dB au-dessus de 7 kHz | un peu plus de corps et d'air |
| **Nuit** | passe-haut 100 Hz ; −6,5 dB à 175 Hz ; −3 dB sous 250 Hz ; −3 dB au-dessus de 5 kHz | écouter bas : le grave traverse moins les murs |
| **Sans correction** | aucun | retrouver le son de la version 0.5.0 |

S'y ajoutent, quel que soit le préréglage :

- **Graves**, de −6 à +6 dB : une cloche à 170 Hz (Q 1,2). Ce n'est pas un plateau : un plateau
  relèverait aussi ce que le passe-haut retire pour protéger la membrane.
- **Aigus**, de −6 à +6 dB : un plateau au-dessus de 5 kHz.
- **Renfort à bas volume** : sous le volume 50, graves et aigus sont relevés peu à peu, jusqu'à +6 et
  +3 dB au volume 10. L'oreille entend moins les extrêmes quand le niveau baisse.

## Ce qui change aussi

- **Les deux voies sont additionnées.** L'ampli et le haut-parleur sont mono : le poste joue
  (gauche + droite) / 2 sur les deux sorties, au lieu de laisser au câble le soin de les mélanger ou
  d'en perdre une. L'enceinte Bluetooth, elle, garde la stéréo et ne reçoit aucune correction : la
  correction est celle de ce coffret.
- **Un limiteur** suit les filtres. À fort volume, un filtre qui relève le son le pousserait
  au-delà de la pleine échelle ; le limiteur baisse alors le niveau d'autant et le rend en 0,15 s,
  au lieu de laisser la sortie écrêter.
- Radio, sonneries des réveils, minuteur et son des touches passent tous par l'égaliseur.
- **Un changement de réglage se fait en fondu**, sur un centième de seconde, des anciens filtres aux
  nouveaux. Basculer d'un coup s'entendrait : un filtre de +6 dB coupé net déplace la sortie de la
  moitié de la pleine échelle.

## Limites

- **Rien n'est mesuré.** Le diamètre intérieur du tube n'est pas connu (27 à 31 mm déplacent
  l'accord de 90 à 102 Hz) et l'étanchéité des panneaux est supposée. Sur ces deux inconnues, la
  réponse de « Normal » reste entre −2,8 et +1,8 dB de 110 à 700 Hz.
- **La protection de la membrane a ses bornes.** Avec « Graves » à +6 ou le renfort à bas volume,
  la course calculée atteint 2,5 mm (2,8 mm avec « Basses + » et « Graves » à +6), pour un son pur
  de 75 Hz à pleine échelle et plein volume : un cas d'école, mais au-delà de la butée. « Sans
  correction » ne protège pas du tout, comme la version 0.5.0.
- **La tension de sortie réelle n'est pas connue.** Les 10 V crête sont le maximum que l'ampli peut
  donner sous 12 V ; le gain entre la sortie du codec et le haut-parleur n'a pas été relevé.
- Une mesure au micro (bruit rose, ou un simple balayage relevé au téléphone) permettrait de
  remplacer le modèle par la réponse vraie : il suffirait de changer la table `PRESETS` du script.

## Fichiers

| Fichier | Rôle |
|---|---|
| `tools/egalisation.py` | modèle du haut-parleur dans son coffret, étude, table des préréglages ; `--ecrire` régénère `eq_presets.h`, `--ajuster` cherche le creux qui aplatit la bosse |
| `firmware/App/audio/eq_presets.h` | table générée, lue par le micrologiciel |
| `firmware/App/audio/eq.c`, `eq.h` | filtres, limiteur, somme des deux voies |
| `firmware/App/audio/audio_out.c` | appel dans l'interruption de la sortie audio, après le volume et le mixage |
| `firmware/App/ui/ui_eq.c` | fenêtre de réglage, avec la courbe de la correction |
| `tests/egaliseur/` | essai sur Mac : courbes, limiteur, changements de réglage sans à-coup, stabilité (`make -C tests/egaliseur`) |
