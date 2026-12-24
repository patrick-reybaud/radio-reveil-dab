# Mise à jour : radio 0.8.0 et module 0.7.0

19 décembre 2026. Deux fichiers à envoyer par Wi-Fi :

| Fichier | Carte | Version |
|---|---|---|
| `outputs/maj-0.8.0/radio_reveil.bin` | radio (STM32) | 0.8.0 |
| `outputs/maj-0.8.0/bt_modem.bin` | module Bluetooth et Wi-Fi (ESP32) | 0.7.0 |

Ils s'installent depuis n'importe quelle version précédente (0.5.0, 0.7.1 pour la radio ; 0.5.0,
0.6.0 pour le module), et contiennent tout ce que les précédentes apportaient
([`MISE_A_JOUR_0.7.md`](MISE_A_JOUR_0.7.md)).

**Rien de tout cela n'a tourné sur une carte** : aucune n'était branchée. Les deux micrologiciels
compilent, leurs parties nouvelles passent leurs essais sur Mac (treize suites), les écrans ont été
regardés dans le simulateur, et une relecture indépendante du code a relevé six défauts, tous
corrigés : réseau perdu si la mémoire des réglages du module tombe en panne, changement de réseau
pendant une connexion en cours, renvoi possible d'un mot de passe vide, Wi-Fi coupé sous la page
dans un cas rare, fenêtres du Wi-Fi et du clavier refermées trop tôt, message « aucun réseau » au
lieu d'« injoignable ». Le Wi-Fi lui-même (recherche des réseaux, connexion, page servie sans point
d'accès) ne peut pas s'essayer sur Mac : c'est ce qu'il faut regarder en premier sur les cartes,
sur une paire encore accessible par câble.

## Ce qui change

### Le Wi-Fi se règle sur l'écran de la radio, et nulle part ailleurs

Réglages → **Wi-Fi** (nouvel onglet) :

- **Choisir un réseau** : le module cherche les réseaux à portée (quelques secondes) et les liste,
  du plus fort au plus faible. Toucher le sien ouvre un **clavier tactile** pour le mot de passe :
  AZERTY, majuscules (un appui : une lettre ; deux appuis : verrouillées), chiffres et signes
  (« 123 »), autres signes et lettres accentuées (« #+= »). Le mot de passe est affiché pendant la
  saisie ; la touche à l'œil le masque.
- **Autre réseau…** : pour un réseau qui ne s'annonce pas, on saisit son nom puis son mot de passe.
- Le module **essaie aussitôt** le réseau et l'écran dit le résultat : relié, avec l'adresse ; mot
  de passe refusé ; réseau introuvable. En cas de refus, « Ressaisir le mot de passe ».
- **Essayer la connexion** refait cet essai plus tard ; **Oublier ce réseau** l'efface (deux appuis).
- L'onglet rappelle aussi si la **clé Radio France** est enregistrée.

Ce réseau sert au replay et à la mise à jour sans fil. Le Wi-Fi reste éteint en dehors : l'onglet
dit alors « Enregistré. Le Wi-Fi ne s'allume que pour le replay et la mise à jour ».

**Supprimé**, comme demandé :

- le point d'accès « Tuner-1975 » que le module ouvrait pendant une mise à jour ;
- le formulaire « Réseau Wi-Fi de la maison » de la page web ;
- la commande `WIFI <nom> <mot de passe>` de la liaison (elle ne se tapait que sur la console de la
  radio, par câble).

Conséquence à connaître : **la page de mise à jour ne s'ouvre plus que par le réseau réglé à
l'écran**. Si la box change de nom ou de mot de passe, on règle le nouveau à l'écran. S'il n'y a
aucun réseau à portée, le partage de connexion d'un téléphone en est un : la radio le rejoint, et
la page s'ouvre depuis ce téléphone.

### La mise à jour sans fil

Réglages → Infos → « Mise à jour sans fil ». Le module redémarre sans Bluetooth, rejoint le réseau
de la maison, et l'écran affiche :

1. l'adresse de la page (`http://192.168.x.y`), à ouvrir depuis un ordinateur ou un téléphone
   relié au même réseau ;
2. la clé de 10 chiffres à lui donner ;
3. le rappel : fichier de la radio ou du module, clé Radio France.

Si aucun réseau n'est réglé, ou s'il est injoignable, la fenêtre le dit et propose « Régler le
Wi-Fi » : on choisit le réseau, et la fenêtre de mise à jour revient d'elle-même avec l'adresse.
Tant que le réseau manque, le module réessaie toutes les quinze secondes.

### La clé Radio France se colle dans la page

En bas de la page de mise à jour : « Clé Radio France, pour le replay ». On y colle la clé de
l'Open API, « Enregistrer la clé ». Le module la garde, ne la réaffiche jamais, et demande aussitôt
à Radio France si elle est acceptée : l'état en haut de la section passe à « enregistrée, acceptée
par Radio France », ou « refusée ». « Effacer la clé » l'oublie. Comme les envois de fichiers,
cela demande la clé de session affichée sur l'écran de la radio.

Une clé déjà donnée au module (par `tools/replay_key.py`) reste en place : rien à refaire.

### Recherche par mots dans le replay

Dans l'écran Replay d'une station, la **loupe** à gauche des flèches ouvre le clavier. On tape un
ou plusieurs mots du titre d'une émission : accents et majuscules sans importance, chaque mot peut
n'être qu'un début (« affaire sens » trouve *Affaires sensibles*). Les émissions trouvées
s'affichent ; en toucher une montre ses épisodes, comme la touche de droite d'une ligne du
programme. « Autres mots » relance une recherche.

La recherche reste dans la station qu'on écoute : sur France Inter, elle porte sur les émissions de
France Inter.

L'Open API de Radio France **n'a pas de fonction de recherche**. Le module lit donc la liste des
émissions de la station (1 517 pour France Inter, cent par demande, soit 16 demandes) et cherche
lui-même dans les titres. La première recherche prend de dix à trente secondes, les émissions
trouvées s'affichant au fil de la lecture ; les suivantes sont immédiates tant que le poste reste
allumé. Chaque première recherche après une veille compte pour 16 des 1 000 demandes du jour.

### Écran principal et effets

La radio 0.8.0 contient aussi le nouvel écran principal (pause, −10 s, +10 s) et la fenêtre
« Effets », écrits en parallèle : voir [`EFFETS.md`](EFFETS.md).

## Deux réponses

### Pourquoi *Affaires sensibles* n'y est pas

Parce que Radio France ne donne pas ses fichiers par l'Open API. Mesuré le 19 décembre avec la clé
du projet : sur ses 40 dernières diffusions (18 jours), **2 seulement** ont un fichier à écouter,
celles du 18 décembre et du 27 novembre. Les autres sont annoncées, sans fichier. La recherche la
trouvera donc, et n'affichera que ces deux épisodes.

Les épisodes existent ailleurs : dans le **flux podcast public** de l'émission (celui que lisent
les applications de podcasts), 166 épisodes du 21 septembre au 18 décembre. Mais 165 sur 166 y sont
en **AAC (fichiers M4A)**, alors que le replay de la radio ne lit que le **MP3**, le seul format de
l'Open API. Même constat sur *Le Masque et la Plume*, *La Terre au carré* et *Grand bien vous
fasse*. Les lire demande deux choses que cette version ne fait pas :

- trouver l'adresse du flux : elle n'est pas dans l'Open API (son champ « podcast » répond par une
  erreur), seulement dans la page web de l'émission ;
- lire du M4A : le décodeur AAC existe déjà dans la radio (c'est celui du DAB+), il manque la
  lecture du fichier M4A lui-même, que le module ferait avant d'envoyer le son.

C'est faisable, et c'est la suite logique de la recherche ; ce n'est pas dans cette version.

### Comment écouter « Mon petit France Inter »

> **Corrigé le 24 décembre 2026.** Ce paragraphe disait à tort qu'elle n'est pas dans le DAB+. Elle y
> est, sous le nom « MON PETIT INTER », sur le multiplex de France Inter (Métropolitain 2, canal
> 8B) : le balayage du projet du 27 octobre la contient. Et les radios en ligne existent depuis la
> radio 0.12.0 ([`MISE_A_JOUR_0.12.md`](MISE_A_JOUR_0.12.md)). Le texte d'origine suit.

Aujourd'hui, on ne peut pas. C'est une radio diffusée par Internet seulement : elle n'est pas dans
le DAB+, et l'Open API ne la connaît pas (pour France Inter, elle ne propose qu'une radio en
ligne, « La musique d'Inter »). Son flux existe pourtant
(`https://icecast.radiofrance.fr/monpetitfranceinter-midfi.mp3`, en MP3, que la radio sait
décoder). Il manque à la radio l'écoute d'un flux en direct par le Wi-Fi : le replay ne sait lire
que des fichiers. Ce serait une nouvelle source, « radios en ligne », à côté du DAB+.

En attendant, ses émissions pour enfants qui sont aussi des émissions de France Inter (*Les
Odyssées*, *Bestioles*…) se trouvent par la recherche, avec la même limite que ci-dessus sur les
épisodes disponibles.

## Bruit de fond : ce que l'essai sur le poste a montré

Essai fait par l'utilisateur le 19 décembre, fenêtre « Bruit de fond » : tout coupé, il reste deux
« tac » brefs, plus longs à 200 MHz qu'à 400 ; c'est l'allumage du récepteur DAB qui ajoute le plus
de bruit. Le bruit suit donc l'activité du processeur, pas une fréquence : chaque « tac » est un
redessin de l'écran (dans cette fenêtre, la ligne « En ce moment : … MHz, charge … % »), qui dure
deux fois plus longtemps à 200 MHz. **Le cœur à 200 MHz n'améliore rien, au contraire** :
l'interrupteur « Processeur à 400 MHz au lieu de 200 » de cette fenêtre est gardé une fois mis.

Ce que le logiciel ne peut pas corriger : le volume est réglé avant le convertisseur, et l'ampli
amplifie toujours au maximum. À volume moyen, la musique sort de la Discovery 20 à 30 dB sous son
maximum, alors que tout ce qui se glisse entre la Discovery et l'ampli est amplifié en entier.
Deux essais disent où le bruit entre : un casque sur la prise de la Discovery, DAB allumé (le
bruit y est-il ?), puis la Discovery alimentée par une batterie USB, ampli sur son 12 V (le bruit
disparaît-il ?). Le remède qui vaut dans les deux cas est un atténuateur à l'entrée de l'ampli, ou
un gain d'ampli plus faible, et un volume réglé plus haut.

## Envoyer les deux fichiers

Dans cet ordre : **la radio d'abord, le module ensuite**. C'est plus important encore qu'avant :
la radio 0.8.0 sait régler le Wi-Fi du nouveau module, pas l'ancienne.

### 1. La radio

Comme d'habitude, avec le module encore ancien : Réglages → Infos → « Mise à jour sans fil »,
rejoindre « Tuner-1975 » (mot de passe : la clé) ou passer par l'adresse du réseau de la maison si
l'écran en donne une, ouvrir la page, taper la clé, envoyer `radio_reveil.bin`. La radio redémarre
en veille et annonce « Radio mise à jour : version 0.8.0 ».

Avec la radio 0.8.0 et le module ancien, tout marche comme avant. L'onglet Wi-Fi dit « Module à
mettre à jour » et la loupe du replay n'apparaît pas : les deux demandent le module 0.7.0.

### 2. Le module

1. Rouvrir « Mise à jour sans fil » : la clé a changé.
2. **Ouvrir la page par l'adresse du réseau de la maison** (« ou, depuis le Wi-Fi de la maison :
   http://… »), pas par « Tuner-1975 » : ce réseau disparaît avec la nouvelle version. Si l'écran
   ne donne pas cette adresse, le module ne connaît pas encore le réseau de la maison : ce n'est
   pas bloquant, voir le point 5.
3. Sous « Micrologiciel du modem Bluetooth (ESP32) », envoyer `bt_modem.bin`.
4. Le module redémarre sur la 0.7.0, **à l'essai**, et rejoint le réseau de la maison. L'écran de
   la radio affiche l'adresse de la page et la clé. Garder la page ouverte : en retrouvant le
   module, elle confirme la version (« Module mis à jour : version 0.7.0, confirmée »). Si
   l'adresse a changé, ouvrir celle de l'écran et y retaper la clé.
5. Si l'écran affiche **« Aucun réseau Wi-Fi n'est réglé »** : toucher « Régler le Wi-Fi », choisir
   le réseau, donner son mot de passe. La fenêtre revient avec l'adresse ; ouvrir la page et taper
   la clé confirme la version. Il y a vingt minutes pour le faire.
6. Sans page rouverte dans les vingt minutes, l'ancienne version du module revient d'elle-même,
   avec son point d'accès.

À ne pas faire : envoyer le module 0.7.0 à une radio encore ancienne **sans réseau de la maison
enregistré**. Rien ne casse (personne ne peut ouvrir la page, donc l'ancienne version revient au
bout de vingt minutes), mais c'est vingt minutes perdues.

Si le module 0.7.0 se retrouve tout de même avec une radio ancienne et un réseau enregistré, la
mise à jour reste possible : l'ancienne fenêtre affiche le nom du réseau de la maison à la place de
« Tuner-1975 », suivi de « mot de passe » et de la clé. Ce libellé date de l'ancienne version : la
clé est celle de la page, pas le mot de passe du réseau. L'adresse affichée est la bonne.

### 3. Ensuite

- Réglages → Wi-Fi : le réseau, « Essayer la connexion », et la ligne « Clé Radio France ».
- Si la clé est absente : rouvrir la mise à jour, coller la clé dans la page.

## Vérifier ensuite

- [ ] Réglages → Infos : « Logiciel 0.8.0 ». Page de mise à jour : « Modem 0.7.0 ».
- [ ] Réglages → Wi-Fi → « Choisir un réseau » : la liste apparaît en quelques secondes, le réseau
      de la maison y est, marqué « enregistré ».
- [ ] Mot de passe faux, exprès : « Mot de passe refusé par le réseau », en moins de trente
      secondes ; puis le bon : « Relié », avec l'adresse.
- [ ] Un téléphone qui joue en Bluetooth pendant la recherche des réseaux : le son peut hacher
      deux ou trois secondes, pas plus. Me le dire si c'est pire.
- [ ] « Oublier ce réseau », puis « Mise à jour sans fil » : « Aucun réseau Wi-Fi n'est réglé » ;
      « Régler le Wi-Fi » ramène à la fenêtre avec l'adresse.
- [ ] La page s'ouvre à l'adresse affichée ; l'état de la clé Radio France y figure ; coller la
      clé donne « acceptée par Radio France ».
- [ ] Replay, loupe, « masque » : *Le Masque et la Plume* apparaît, ses épisodes s'ouvrent. Temps
      de la première recherche, et de la deuxième.
- [ ] Écouter un épisode, puis le direct : comme avant.
- [ ] Débrancher la box pendant que la fenêtre de mise à jour est ouverte : « Réseau injoignable »,
      puis l'adresse revient seule une fois la box rallumée.

## Revenir en arrière

- **La radio** : comme avant. Elle revient seule à la version précédente si elle ne démarre pas ou
  perd le module ; bouton de façade tenu 5 s à la mise sous tension pour forcer le retour.
- **Le module** : « Module : version précédente » dans la fenêtre de mise à jour. L'ancienne
  version revient avec son point d'accès et son formulaire.
- Les réglages (réseau, clé, appairages Bluetooth) restent dans le module d'une version à l'autre.

## Reconstruire les fichiers

```sh
cmake -S firmware -B firmware/build -G Ninja && ninja -C firmware/build     # firmware/build/radio_reveil.bin
. ~/esp/esp-idf-v5.5.6/export.sh && idf.py -C esp32 build                   # esp32/build/bt_modem.bin
make -C tests/wifi && make -C tests/replay                                  # essais des parties nouvelles
```
