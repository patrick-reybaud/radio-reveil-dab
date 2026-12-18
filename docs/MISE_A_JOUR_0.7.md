# Mise à jour : radio 0.7.1 et module 0.6.0

19 décembre 2026. Deux fichiers à envoyer par Wi-Fi, depuis la version 0.5.0 des deux cartes :

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.7.1/radio_reveil.bin` | radio (STM32) | 0.7.1 |
| `outputs/maj-0.7.1/bt_modem.bin` | module Bluetooth et Wi-Fi (ESP32) | 0.6.0 |

Les quatre combinaisons se parlent : rien n'a changé dans les échanges entre les deux cartes. La
radio 0.7.1 contient tout ce qui était prévu pour les 0.6.0 et 0.7.0, qui n'ont pas été diffusées ;
elle y ajoute l'extinction du circuit Ethernet de la Discovery.

**Rien de tout cela n'a tourné sur une carte** : aucune n'était branchée. Les deux micrologiciels
compilent ; leurs parties nouvelles passent leurs essais sur Mac (onze suites, dont la veille face à
un mode Stop simulé, le codec du module et le circuit Ethernet face à des circuits simulés, plus le
simulateur de l'interface)
et deux relectures indépendantes du code ont été faites, leurs remarques corrigées. Ce
sera aussi la première mise à jour sans fil installée par le chargeur de démarrage 2, et la première
du module avec sa mise à l'essai : ces deux mécanismes n'ont été essayés que sur Mac
(`docs/BLUETOOTH_ESP32.md`, §10, « À vérifier sur les cartes »). Le plus sûr est d'essayer d'abord
sur une paire de cartes encore accessible par câble.

## Ce qui change dans la radio

### Marche et veille

Réglages → Affichage, « Radio éteinte, l'écran » :

- **affiche l'heure** (par défaut) : comme avant.
- **s'éteint** : l'écran s'éteint dès qu'on éteint la radio, sans les 20 s d'horloge d'avant. Le
  son, le récepteur et le module sont coupés, le processeur est à l'arrêt. Le bouton rallume la
  radio d'un seul appui (il en fallait deux). Les autres retours en veille (réveil arrêté, rappel,
  mise sous tension) montrent encore l'heure 20 s avant d'éteindre.
- **« Écran éteint : un toucher montre l'heure »** (option, éteinte par défaut) : toucher l'écran
  éteint affiche l'heure six secondes, puis l'écran se rendort. Ni le son ni le module ne sont
  rallumés pour cela. Un second toucher pendant que l'heure est affichée fait apparaître les menus,
  comme dans la veille ordinaire.

L'appui long (3 s) reste l'arrêt complet, quel que soit le réglage : seuls le bouton et l'heure d'un
réveil relancent le poste, et le toucher n'y fait rien.

Pour surveiller l'écran, le processeur ne tourne pas au ralenti : il est arrêté, et c'est le
contrôleur du tactile qui le réveille par une ligne d'interruption, comme il le fait déjà dans la
veille à l'heure affichée. C'est moins que n'importe quelle marche lente. Ce qui n'est pas vérifié :
que ce contrôleur réponde encore quand la dalle dort. Si ce n'était pas le cas, l'écran resterait
simplement noir au toucher ; le bouton, lui, fonctionne toujours.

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
- **Le circuit Ethernet de la carte est éteint au démarrage** (`firmware/App/power/ethphy.c`). Il
  était alimenté, cherchait un correspondant et fournissait en permanence une horloge de 50 MHz au
  processeur. Sa fiche (LAN8742A, tableau 5-5) donne 3,2 mA dans ce sommeil, contre 34 à 59 mA en
  service ; ce qu'il consomme sans câble branché n'y figure pas, le gain réel est donc à mesurer.
  L'horloge de 50 MHz s'arrête avec lui (§3.8.3.1). Cela demande que les ponts de soudure de la
  carte aient été déplacés (SB8 fermé, SB21 ouvert : UM2411, §6.7) ; sur une carte d'origine le
  circuit n'entend pas l'ordre, et rien ne change. Réglages → Infos le dit : « Ethernet éteint », ou
  « Ethernet sans réponse ».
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

## Ce qui change dans le module (ESP32)

Une seule chose : **le codec audio de la carte est mis en veille au démarrage** (`esp32/main/board.c`).
Le module ne s'en sert pas, le son passe par la liaison avec la radio. À la mise sous tension ses
convertisseurs sont déjà coupés ; restait sa référence de tension. Quatre écritures sur son bus
(interne au module, broches IO33 et IO32, sans rapport avec la liaison), prises dans le guide du
fabricant du codec et dans son pilote, l'éteignent. Un cinquième registre, qui commande la
polarisation de sa partie analogique, garde sa valeur de mise sous tension : je n'ai pas trouvé de
description sûre de ses bits. Le gain n'a pas été mesuré ; je l'estime à moins d'un milliampère.

La page de mise à jour le dit après le numéro de version : « codec audio de la carte en veille ».
« absent » ou « sans réponse » voudraient dire que le codec n'a pas répondu ; le module marche
alors comme avant.

C'est surtout une version sans enjeu pour **essayer la mise à jour sans fil du module** et son
retour en arrière.

## Ce qui dort, et ce qui ne peut pas dormir

| Organe | Radio allumée | Veille, heure affichée | Veille, écran éteint | Arrêt complet |
|---|---|---|---|---|
| Processeur de la Discovery | 200 MHz, 400 à la demande | arrêté, réveillé un instant toutes les 15 s | idem | arrêté |
| Second cœur (Cortex-M4) | jamais démarré | — | — | — |
| Écran | allumé | image gardée par la dalle, lien au repos | dalle en sommeil, rétroéclairage coupé | idem |
| Tactile | lu 100 fois par seconde | réveille le poste | réveille le poste si l'option est mise | sans effet |
| Circuit Ethernet de la Discovery | éteint dès le démarrage (radio 0.7.1) | éteint | éteint | éteint |
| Codec audio de la Discovery | sortie casque seule | éteint | éteint | éteint |
| Ampli du haut-parleur | 12 V présent | coupé 3 s après l'arrêt du son | coupé | coupé |
| Dongle DAB | alimenté | 5 V coupé | coupé | coupé |
| SDRAM | active | auto-rafraîchissement | idem | idem |
| ESP32 entier | en marche | tenu en reset | tenu en reset | tenu en reset |
| Wi-Fi de l'ESP32 | éteint hors replay et mise à jour | — | — | — |
| Codec de l'Audio Kit | en veille (module 0.6.0) | — | — | — |
| Amplis de l'Audio Kit | jamais mis en route (commande tirée à la masse sur la carte) | — | — | — |

Laissé tel quel, et pourquoi :

- **Sonde ST-LINK** de la carte : alimentée en permanence, sans commande accessible au processeur.
- **Horloge de 60 MHz du circuit USB** : elle tourne tant que la carte est éveillée. La couper
  demande une séquence que ce projet n'a jamais essayée ; là, le risque est réel (le récepteur DAB
  passe par ce circuit).
- **Sommeil du processeur entre deux tâches, radio allumée** : non. Son courant battrait au rythme
  des interruptions (1 000 Hz, 100 Hz), ce qui est précisément ce qu'on entend dans un ampli sur la
  même masse. Il tourne en continu, mais deux fois moins vite.
- **Horloges de débogage en mode Stop** (`POWER_DEBUG` dans `power.c`) : les couper économiserait en
  veille, mais la veille n'a jamais tourné sans elles. À essayer sur table, pas boîtier fermé.
- **Fréquences des bus** (SDRAM 100 MHz, QSPI, écran) : inchangées. Les baisser demande de
  recalculer le rafraîchissement de la SDRAM et les délais de la flash externe, sans pouvoir
  l'essayer.

## Envoyer les deux fichiers

Dans cet ordre : **la radio d'abord, le module ensuite**. La radio sait revenir seule à la version
précédente et garde un retour forcé par le bouton ; le module n'a que sa mise à l'essai. Si le
module devait mal tourner, autant que la radio soit déjà à jour.

### La radio

1. Radio allumée : Réglages → Infos → « Mise à jour sans fil ». L'écran affiche le réseau
   « Tuner-1975 », une clé de 10 chiffres et l'adresse de la page.
2. Sur l'ordinateur ou le téléphone, rejoindre le réseau « Tuner-1975 » (mot de passe : la clé), ou
   rester sur le réseau de la maison si l'écran y donne une adresse.
3. Ouvrir la page (`http://192.168.4.1` sur le réseau du poste), y taper la clé, puis, sous
   « Micrologiciel de la radio », choisir `radio_reveil.bin` et « Envoyer à la radio ». En ligne
   de commande :
   `curl -H "X-Update-Key: <clé>" --data-binary @outputs/maj-0.7.1/radio_reveil.bin http://192.168.4.1/radio`
4. La barre avance (une dizaine de secondes), la radio vérifie le fichier, sauvegarde la version
   0.5.0, puis l'écran reste noir une vingtaine de secondes pendant l'installation.
5. La radio redémarre **en veille**. Une vingtaine de secondes plus tard l'écran annonce « Radio
   mise à jour : version 0.7.1 ». Si la version ne se confirme pas, la 0.5.0 revient d'elle-même.

### Le module

1. Rouvrir « Mise à jour sans fil » : la clé a changé.
2. Sur la page, sous « Micrologiciel du modem Bluetooth (ESP32) », choisir `bt_modem.bin` et
   « Envoyer au modem ».
3. Le module redémarre sur la nouvelle version, **à l'essai**. **Garder la page ouverte** : c'est
   elle qui confirme la version en retrouvant le module (il faut qu'elle ait la clé). Elle affiche
   alors « Modem 0.6.0 · codec audio de la carte en veille » et « Nouvelle version du modem
   confirmée ». L'écran du poste l'annonce aussi.
4. Si personne ne rouvre la page dans les vingt minutes, ou si le module ne retrouve pas la radio,
   l'ancienne version revient d'elle-même. « Module : version précédente », dans la fenêtre du
   poste, le fait à la demande.

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.7.1 », « Processeur 200 MHz, charge … %  ·  Ethernet éteint ».
      « Ethernet sans réponse » : le circuit n'a pas reçu l'ordre (ponts SB8 et SB21 ?), me le dire.
- [ ] Une station en HE-AAC v2 avec diaporama (FIP, France Inter) pendant dix minutes, sans toucher
      l'écran : pas de coupure, et la charge affichée. Au-dessus de 70 %, me le dire : le seuil de
      retour à 400 MHz est à revoir.
- [ ] Toucher l'écran : l'interface est aussi vive qu'avant.
- [ ] Égaliseur : « Sans correction » puis « Normal » sur une voix d'homme, puis sur de la musique.
      Le creux doit alléger le grave sans le vider ; sinon « Graves » le rattrape, et la valeur
      trouvée m'intéresse.
- [ ] Un réveil et le minuteur sonnent comme avant.
- [ ] Veille, « affiche l'heure » : l'heure reste affichée et avance, le bouton rallume.
- [ ] Veille, « s'éteint » : l'écran s'éteint dès l'arrêt de la radio ; un appui sur le bouton la
      rallume ; un réveil programmé quelques minutes plus tard sonne, écran allumé.
- [ ] Avec « un toucher montre l'heure » : toucher l'écran éteint affiche l'heure six secondes ;
      l'heure affichée est la bonne, pas une image ancienne ; un second toucher montre les menus.
- [ ] Appui long depuis chaque réglage : arrêt complet, le toucher ne fait rien, le bouton relance.
- [ ] « Bruit de fond » : faire le tableau ci-dessus et noter ce qui change le bruit.
- [ ] Bluetooth : le téléphone joue sur le poste, le poste joue sur l'enceinte.
- [ ] Module : la page de mise à jour affiche « Modem 0.6.0 · codec audio de la carte en veille ».

## Revenir en arrière

- **La radio ne démarre pas ou perd le module** : rien à faire, la 0.5.0 revient après trois
  démarrages ou 90 s sans liaison.
- **Elle démarre mais quelque chose ne va pas** (son, écran, veille) : débrancher le poste, tenir le
  bouton de façade 5 s en le rebranchant. Le chargeur remet la 0.5.0. Les réglages sont gardés :
  les nouveaux occupent des octets que la 0.5.0 ignore.
- **La veille écran éteint se comporte mal** : Réglages → Affichage → « affiche l'heure » rend la
  veille d'avant.
- **Le cœur à 200 MHz pose un problème** : Réglages → Infos → « Bruit de fond » → « Processeur à
  400 MHz au lieu de 200 ». Ce choix est gardé.
- **L'égaliseur déplaît** : « Sans correction » rend le son de la 0.5.0 (aux deux voies additionnées
  près).
- **Le module** : « Module : version précédente » dans la fenêtre de mise à jour.

## Reconstruire les fichiers

```sh
cmake -S firmware -B firmware/build -G Ninja && ninja -C firmware/build     # firmware/build/radio_reveil.bin
. ~/esp/esp-idf-v5.5.6/export.sh && idf.py -C esp32 build                   # esp32/build/bt_modem.bin
```
