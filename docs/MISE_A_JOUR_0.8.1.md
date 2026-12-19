# Mise à jour : radio 0.8.1 et module 0.7.1

19 décembre 2026. Quatre retouches demandées après l'essai de la 0.8.0. Deux fichiers :

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.8.1/radio_reveil.bin` | radio (STM32) | 0.8.1 |
| `outputs/maj-0.8.1/bt_modem.bin` | module Bluetooth et Wi-Fi (ESP32) | 0.7.1 |

Ils contiennent tout ce qu'apportaient la radio 0.8.0 et le module 0.7.0
([`MISE_A_JOUR_0.8.md`](MISE_A_JOUR_0.8.md)).

**Rien de tout cela n'a tourné sur une carte.** Les deux micrologiciels compilent, les essais sur
Mac passent (`make -C tests/replay`, essais de l'application), et chaque point a été regardé dans
le simulateur. Une relecture indépendante du code a relevé quatre défauts mineurs, tous corrigés :
touche « Favori » redessinée en continu, son de touche manquant quand le doigt dérivait de côté,
nom de station trop long pour le bandeau du replay, adresse d'émission gardée par le module d'une
demande à la suivante.

## Ce qui change

### Émissions favorites

Dans le replay, l'écran des épisodes d'une émission a une touche **« ★ Favori »** à droite du
titre. Un appui range l'émission dans les favoris (la touche devient ambre), un second l'en retire.

Dans l'écran Replay, la touche **★** à gauche de la loupe ouvre la liste des émissions favorites.
En toucher une montre ses épisodes, sans passer par la recherche ni par le programme du jour.

Pour *Affaires sensibles* : Replay → loupe → « affaires » → toucher l'émission → « ★ Favori ». Les
fois suivantes : Replay → ★ → *Affaires sensibles*.

- La liste est gardée par la radio, comme les présélections : elle survit aux coupures de courant
  et aux mises à jour. 24 émissions au plus.
- Elle réunit les émissions de toutes les stations ; le nom de la station est rappelé à droite.
  On l'ouvre depuis l'écran Replay, quelle que soit la station écoutée parmi celles qui en ont un
  (France Inter, France Culture, France Musique, franceinfo, les « ici »). En écoutant FIP ou une
  radio privée, il n'y a pas de touche Replay, donc pas d'accès aux favoris.
- La touche « ★ Favori » **demande le module 0.7.1** : c'est lui qui donne à la radio l'adresse de
  l'émission. Avec un module plus ancien elle n'apparaît pas, le reste marche comme avant.
- Les favoris ne changent pas les épisodes proposés : pour *Affaires sensibles*, Radio France ne
  donne toujours que quelques fichiers par cette voie (voir la notice 0.8).

### Plus de son de touche quand on fait défiler

Dans une liste qui défile (stations, replay, réseaux Wi-Fi, enceintes, menu déroulant long) et sur
les molettes (minuteur, heure d'un réveil), le son de touche ne vient plus à l'appui mais au
relâchement, et seulement si le doigt n'a pas glissé : faire défiler est silencieux, choisir une
ligne fait toujours « clic ». Dans la liste des stations, l'appui long (mémoriser une
présélection) fait son « clic » au moment où la fenêtre s'ouvre.

Partout ailleurs (boutons, curseurs, interrupteurs), le son reste immédiat, à l'appui.

### La nuit, l'heure réveillée reste au niveau de nuit

Poste en veille, pendant les heures de nuit : un toucher (pour voir l'heure, ou les menus) ne
relève plus l'éclairage à 40 %. L'écran reste au niveau « Luminosité de nuit » réglé. C'est vrai
aussi avec « l'écran s'éteint » et « un toucher montre l'heure ».

Inchangé : le jour, un toucher en veille donne le plein éclairage 20 secondes ; radio allumée la
nuit, l'écran est à 40 % au moins ; un réveil ou le minuteur qui sonnent relèvent l'éclairage.

### « Bruit de fond » retiré des Infos

Réglages → Infos ne propose plus que « Mise à jour sans fil ». L'interrupteur « Processeur à
400 MHz au lieu de 200 » se trouvait dans la fenêtre retirée : **son réglage reste tel qu'il est
en mémoire**, il ne se change plus à l'écran (console, par câble : `screen bruit` rouvre la fenêtre).

## Envoyer les deux fichiers

Comme pour la 0.8.0 : Réglages → Infos → « Mise à jour sans fil », ouvrir l'adresse affichée,
taper la clé, envoyer `radio_reveil.bin` ; rouvrir la mise à jour (la clé a changé) et envoyer
`bt_modem.bin`, puis garder la page ouverte jusqu'à « Module mis à jour : version 0.7.1,
confirmée ».

L'ordre n'a pas d'importance cette fois : chaque carte marche avec l'ancienne version de l'autre.
Si le poste est encore en radio 0.7.1 et module 0.6.0, suivre la notice 0.8 avec ces deux
fichiers-ci à la place des siens.

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.8.1 », et plus de touche « Bruit de fond ».
- [ ] Liste des stations : la faire défiler sans un son ; toucher une station : « clic » et elle
      joue ; appui long : « clic » et la fenêtre des présélections.
- [ ] Molettes du minuteur : silencieuses quand on les fait tourner.
- [ ] La nuit (ou en réglant « Nuit de » sur l'heure qu'il est), poste en veille : toucher
      l'écran, l'éclairage ne bouge pas.
- [ ] Replay → loupe → une émission → « ★ Favori » : « Ajoutée aux favoris », touche ambre.
- [ ] Éteindre puis rallumer la radio : Replay → ★ → l'émission s'ouvre sur ses épisodes, un
      épisode se lit.
- [ ] « ★ Favori » une seconde fois : « Retirée des favoris », elle n'est plus dans la liste.

## Revenir en arrière

Comme avant, pour chaque carte séparément. Les favoris restent en mémoire ; une radio 0.8.0 ne
les montre pas, sans y toucher.

## Reconstruire les fichiers

```sh
cmake -S firmware -B firmware/build -G Ninja && ninja -C firmware/build     # firmware/build/radio_reveil.bin
. ~/esp/esp-idf-v5.5.6/export.sh && idf.py -C esp32 build                   # esp32/build/bt_modem.bin
make -C tests/replay && (cd sim/build && ninja && ./test_app)               # essais
```
