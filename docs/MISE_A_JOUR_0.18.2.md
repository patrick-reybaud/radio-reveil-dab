# Radio 0.18.2, module 0.17.2 : volumes d'abord, synchronisation ensuite

27 décembre 2026. Les deux vont ensemble : installez la radio et le module.

## Pourquoi la mesure échouait

« Le poste a été entendu, mais pas l'enceinte, ou trop peu ». Rejouée sur ordinateur, l'ancienne mesure donne
exactement ce message dans trois cas :

- le poste arrive au micro 18 dB plus fort que l'enceinte, ou davantage (à 12 dB elle réussissait encore) ;
- le retard de l'enceinte glisse de 0,4 ms d'une mesure à la suivante, ce qui est courant en Bluetooth ;
- l'enceinte se coupe pendant les silences, et avale le début du son qui suit.

Le premier correspond à ce qui a été constaté sur le poste, où l'enceinte était bien plus faible ; rien ne dit que
les deux autres n'y étaient pas aussi. Les trois sont traités.

## Ce qui change

### La mesure avec le téléphone

- **Étape 1, les volumes.** Le poste et l'enceinte jouent l'un après l'autre. Ce qui ne s'entend pas est monté, ce
  qui sature est baissé, sans rien demander. Le résultat est gardé aussitôt.
- **Étape 2, la synchronisation**, une fois les deux aussi forts. Si elle échoue, elle recommence seule une fois, et
  les volumes de l'étape 1 restent réglés.
- **Pour finir, à l'oreille** : quatre bips que les deux jouent ensemble, puis un bruit dans chacun.
- Il est inutile de toucher au volume du poste avant : les bips ont le leur, borné par le volume maximal réglé.
- Comptez 40 secondes, une minute et demie au plus.
- En cas d'échec, un bouton permet de garder ce que le micro a entendu. Le fichier reste dans le téléphone tant que
  vous ne l'envoyez pas.

### L'enceinte plus forte quand elle joue avec le poste

Les deux recevaient le même signal, et une petite enceinte ne s'entendait presque pas. Le réglage ne savait que
baisser le poste. Désormais l'écart est **compensé des deux côtés** :

- en bas de la molette, l'enceinte est montée ;
- en haut, elle joue à son maximum et le poste est baissé ;
- l'écart entre les deux reste le même à tous les volumes, jusqu'à 25 dB (20 avant).

Au même cran, le poste joue donc un peu moins fort qu'avant quand l'enceinte est là : montez la molette. Un réveil
sonne toujours à son volume entier dans le poste.

Une enceinte jamais réglée part avec le poste 12 dB en dessous d'elle.

### Le réglage à l'oreille

Un bouton **« Bips d'essai »**, sur le poste (Réglages › Bluetooth, « Poste et enceinte ») et dans la page. Pendant
qu'ils jouent, le retard et les volumes se retouchent et s'entendent aussitôt : bien réglés, les bips du poste et de
l'enceinte n'en font qu'un.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| Bips de mesure et d'essai, son grave qui tient l'enceinte éveillée | `firmware/App/audio/bips.c` |
| Niveau de chaque côté, loi de volume à deux | `firmware/App/audio/audio_out.c` |
| Messages `SYNC BIPS <cycles> <poste> <enceinte>` et `SYNC ESSAI <cycles>` | `firmware/App/bt/duoctl.c`, `esp32/main/synchro.c` |
| Écoute, calcul, déroulement en deux étapes | `esp32/main/page.html` |
| Bips d'essai sur l'écran | `firmware/App/ui/ui_duo.c` |

Le retard se mesurait sur deux balayages de 80 ms joués ensemble : le plus fort couvrait l'autre. Il se mesure
maintenant sur deux bruits de 500 ms joués l'un après l'autre, celui de l'enceinte à l'envers pour qu'ils ne se
confondent pas. Chaque cycle est analysé seul, puis les cycles qui s'accordent sont retenus.

## Essais

Sur ordinateur seulement :

- `tests/page` : 75 enregistrements fabriqués avec les vrais bips de la radio, dont une enceinte 36 dB plus faible, un
  retard qui glisse de 3 ms par cycle, 250 ms de son avalé, et quarante pièces qui résonnent.
- `navigateur.js` : la mesure entière dans Chrome face à une pièce simulée, qui rend ce que chaque haut-parleur y
  donnerait au niveau demandé : petite enceinte, enceinte plus forte, pièce bruyante, retard instable, enceinte muette.
- `tests/duo` : les bips à l'échantillon près, l'écart entre les deux à tous les crans de volume, les messages.
- `tests/pageqemu` : le vrai serveur sur un ESP32 émulé.

**Pas encore essayé sur le poste.** Le journal donne le résultat chiffré de chaque écoute (« mesure au micro :
volumes … », « mesure au micro : synchro … ») et le volume propre que l'enceinte a accepté.
