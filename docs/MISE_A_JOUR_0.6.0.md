# Mise à jour 0.6.0 de la radio

18 décembre 2026. Un seul fichier à envoyer par Wi-Fi : `radio_reveil.bin`, version 0.6.0. Le module
ESP32 reste en 0.5.0, les deux versions se parlent comme avant.

**Rien de cette version n'a tourné sur une carte** : aucune n'était branchée ce jour-là. Elle
compile, et ses parties nouvelles passent leurs essais sur Mac (`make -C tests/egaliseur`,
`make -C tests/horloge`, les neuf suites d'avant, le simulateur), et une relecture indépendante
du code a été faite, dont les cinq remarques sont corrigées. Ce sera aussi la première mise à
jour sans fil installée par le chargeur de démarrage 2 : sa sauvegarde et son retour en arrière ont
été essayés sur Mac seulement (`docs/BLUETOOTH_ESP32.md`, §10, « À vérifier sur les cartes »).
Le plus sûr est de l'essayer d'abord sur une carte encore accessible.

## Ce qui change

### Son

- **Égaliseur** : Réglages → Son → « Égaliseur ». Six préréglages (Normal, Basses +, Voix, Musique,
  Nuit, Sans correction), « Graves » et « Aigus » de −6 à +6 dB, renfort à bas volume, courbe de la
  correction affichée. Étude et valeurs : [`EGALISEUR.md`](EGALISEUR.md).
- **« Normal » est rééquilibré d'office** : le calcul donne au coffret une bosse de +6 dB vers
  160 Hz ; un creux de 5 dB à 175 Hz la ramène à +1 dB. Un passe-haut à 88 Hz retire ce que le
  haut-parleur ne rend pas et qui le ferait talonner à fort volume.
- **Les deux voies sont additionnées** pour l'ampli mono. L'enceinte Bluetooth garde la stéréo, sans
  correction.
- **Limiteur** derrière les filtres : pas de saturation quand un préréglage relève le son à fort
  volume.

### Horloges et consommation de la Discovery

- **Le cœur tourne à 200 MHz au lieu de 400.** Les bus et tous les périphériques gardent leurs
  horloges (200 et 100 MHz) : seuls deux diviseurs s'échangent. Le cœur reprend 400 MHz tout seul
  dès qu'on touche l'écran, ou quand la charge mesurée dépasse 90 % (75 % deux fois de suite), et
  revient à 200 MHz après une minute sous 30 %.
- **Plus de voyant qui clignote** chaque seconde sur la carte.
- **Fronts adoucis** sur les quatre lignes du codec audio (horloge de 12,3 MHz comprise).
- Réglages → Infos montre la vitesse du cœur et sa charge. Console : `cpu`.

### Recherche du bruit de fond

Réglages → Infos → « Bruit de fond ». Tant que la fenêtre est ouverte, l'ampli reste allumé et ne
reçoit que du silence : il ne reste que le bruit. On peut alors, un organe à la fois :

| Geste | Si le bruit change | Piste |
|---|---|---|
| éteindre le module Bluetooth et Wi-Fi | il vient de l'ESP32 : ses émissions radio ou ses appels de courant | baisser sa puissance d'émission, espacer ses écoutes |
| éteindre le récepteur DAB | il vient du dongle USB ou de son alimentation | filtrer son 5 V |
| passer l'écran à 100 %, puis au minimum | il vient du découpage du rétroéclairage | garder l'écran à 100 % radio allumée, ou changer la fréquence de découpage |
| passer le processeur à 400 MHz | il vient de l'alimentation de la carte | garder 200 MHz, baisser encore |
| rien ne change | boucle de masse entre l'ampli et la Discovery (alimentation d'un côté, câble audio de l'autre), ou alimentation de l'ampli | matériel : isolateur de masse sur le câble audio, ou masse du câble levée côté ampli |

Fermer la fenêtre rallume tout. Un réveil ou le minuteur la ferment d'eux-mêmes, et elle se referme
seule après deux minutes sans toucher l'écran. Pendant l'essai, toucher l'écran n'accélère pas le
processeur : il reste à 200 MHz, sauf si la charge exige 400 MHz (la ligne sous l'interrupteur dit
la vitesse du moment). Arrêter le récepteur DAB arrête aussi une émission en replay ; à la
fermeture, c'est le direct qui revient.

**Je ne peux pas promettre que cette version réduit le buzz** : sa cause n'est pas connue, et la
plus probable d'après le câblage (`docs/cablage_shield_alimentation.html`, « Ronflement avec la masse
commune », jamais vérifié) est une boucle de masse, qu'aucun logiciel ne supprime. Les mesures
ci-dessus réduisent ce que le logiciel peut réduire ; la fenêtre sert à savoir où chercher ensuite.

## Ce qui dort, et ce qui ne peut pas dormir

Déjà en place avant cette version, vérifié à la lecture du code :

| Organe | Radio allumée | Veille (heure affichée) | Arrêt complet |
|---|---|---|---|
| Processeur de la Discovery | 200 MHz, 400 à la demande | arrêté (Stop), réveillé 15 s par 15 s | arrêté |
| Second cœur (Cortex-M4) | jamais démarré | — | — |
| Écran | allumé | image gardée par la dalle, lien au repos | dalle en sommeil, rétroéclairage coupé |
| Codec audio | sortie casque seule, micros et sortie haut-parleur du codec éteints | éteint | éteint |
| Ampli du haut-parleur | 12 V présent | coupé 3 s après l'arrêt du son (rallumé pour un réveil, le minuteur, le téléphone) | coupé |
| Dongle DAB | alimenté | 5 V coupé | coupé |
| SDRAM | active | auto-rafraîchissement | auto-rafraîchissement |
| ESP32 entier | en marche | tenu en reset | tenu en reset |
| Wi-Fi de l'ESP32 | éteint hors replay et mise à jour | — | — |
| Codec et amplis de l'Audio Kit | jamais mis en route (commande des amplis tirée à la masse sur la carte) | — | — |

Laissé tel quel, et pourquoi :

- **Micrologiciel de l'ESP32** : inchangé. Son Wi-Fi est déjà coupé hors replay et mise à jour, ses
  amplis sont tenus éteints par la carte, et le module entier s'arrête avec la radio. Il reste son
  codec audio, jamais configuré : d'après sa fiche il attend convertisseurs coupés, ce qui n'a pas
  été mesuré. L'éteindre tout à fait demandait un pilote de plus au démarrage du module, pour un
  gain que j'estime à moins d'un milliampère ; une version du module jamais essayée, boîtier fermé,
  ne valait pas ce gain. Si la fenêtre « Bruit de fond » désigne le module, la suite sera une
  version du module (puissance d'émission, rythme des écoutes), à essayer d'abord sur table.
- **Sonde ST-LINK, prise Ethernet et son oscillateur de 50 MHz** : alimentés par la carte, sans
  commande accessible au processeur (les lignes de gestion de la prise Ethernet ne sont pas reliées
  dans la configuration d'usine de la carte, à ce que j'ai retenu de son manuel : non revérifié).
- **Horloge de 60 MHz du circuit USB** : elle tourne tant que la carte est éveillée. La couper
  demande une séquence que ce projet n'a jamais essayée.
- **Sommeil du processeur entre deux tâches** : non. Son courant battrait au rythme des
  interruptions (1 000 Hz, 100 Hz), ce qui est précisément ce qu'on entend dans un ampli sur la même
  masse. Il tourne en continu, mais deux fois moins vite.
- **Horloges de débogage en mode Stop** (`POWER_DEBUG` dans `power.c`) : les couper économiserait en
  veille, mais la veille n'a jamais tourné sans elles. À essayer sur table, pas boîtier fermé.
- **Fréquences des bus** (SDRAM 100 MHz, QSPI, écran) : inchangées. Les baisser demande de
  recalculer le rafraîchissement de la SDRAM et les délais de la flash externe, sans pouvoir
  l'essayer.

## Envoyer la mise à jour

Le fichier : `outputs/maj-0.6.0/radio_reveil.bin` (son empreinte SHA-256 est à côté).

1. Radio allumée : Réglages → Infos → « Mise à jour sans fil ». L'écran affiche le réseau
   « Tuner-1975 », une clé de 10 chiffres et l'adresse de la page.
2. Sur l'ordinateur, rejoindre le réseau « Tuner-1975 » (mot de passe : la clé), ou rester sur le
   réseau de la maison si l'écran y donne une adresse.
3. Ouvrir la page (`http://192.168.4.1` sur le réseau du poste), y taper la clé, puis, sous
   « Micrologiciel de la radio », choisir le fichier et « Envoyer à la radio ». En ligne de commande :
   `curl -H "X-Update-Key: <clé>" --data-binary @outputs/maj-0.6.0/radio_reveil.bin http://192.168.4.1/radio`
4. La barre avance (une dizaine de secondes), la radio vérifie le fichier, sauvegarde la version
   0.5.0, puis l'écran reste noir une vingtaine de secondes pendant l'installation.
5. La radio redémarre **en veille**. Une vingtaine de secondes plus tard l'écran annonce « Radio
   mise à jour : version 0.6.0 ». Si la version ne se confirme pas, la 0.5.0 revient d'elle-même.

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.6.0 », « Processeur 200 MHz, charge … % ».
- [ ] Une station en HE-AAC v2 avec diaporama (FIP, France Inter) pendant dix minutes, sans toucher
      l'écran : pas de coupure, et la charge affichée. Au-dessus de 70 %, me le dire : le seuil de
      retour à 400 MHz est à revoir.
- [ ] Toucher l'écran : l'interface est aussi vive qu'avant.
- [ ] Égaliseur : « Sans correction » puis « Normal » sur une voix d'homme, puis sur de la musique.
      Le creux doit alléger le grave sans le vider ; sinon « Graves » le rattrape, et la valeur
      trouvée m'intéresse.
- [ ] Un réveil et le minuteur sonnent comme avant.
- [ ] Veille : l'heure reste affichée et avance, le bouton rallume.
- [ ] « Bruit de fond » : faire le tableau ci-dessus et noter ce qui change le bruit.
- [ ] Bluetooth : le téléphone joue sur le poste, le poste joue sur l'enceinte.

## Revenir en arrière

- **La version ne démarre pas ou perd le module** : rien à faire, la 0.5.0 revient après trois
  démarrages ou 90 s sans liaison.
- **Elle démarre mais quelque chose ne va pas** (son, écran) : débrancher le poste, tenir le bouton
  de façade 5 s en le rebranchant. Le chargeur remet la 0.5.0. Les réglages sont gardés : ceux de
  l'égaliseur occupent des octets que la 0.5.0 ignore.
- **Le cœur à 200 MHz pose un problème** : Réglages → Infos → « Bruit de fond » → « Processeur à
  400 MHz au lieu de 200 ». Ce choix est gardé.
- **L'égaliseur déplaît** : « Sans correction » rend le son de la 0.5.0 (aux deux voies additionnées
  près).

## Reconstruire le fichier

```sh
cmake -S firmware -B firmware/build -G Ninja && ninja -C firmware/build
# firmware/build/radio_reveil.bin
```
