# Replay des émissions de Radio France par le Wi-Fi

Écrit le 16 décembre 2026. **Essayé sur Mac seulement** : les deux cartes n'étaient pas branchées.
Ce qui reste à vérifier dessus est au §6.

## 1. Ce que l'on fait à l'écran

En écoutant le direct de France Inter, France Culture, France Musique, franceinfo ou d'une antenne
d'« ici », une touche **Replay** apparaît sous le programme. Elle ouvre les émissions du jour, la
plus récente d'abord ; les flèches remontent jusqu'à 30 jours. Toucher une ligne lance l'émission ;
la touche à droite de la ligne montre les épisodes passés de cette émission, plus loin que 30 jours.

Pendant l'écoute, l'écran radio montre l'émission, un curseur de position, −10 s, pause, +10 s (le
même pas qu'en direct depuis la radio 0.10.0 ; c'était 30 s), la liste et « Revenir au direct ». Le
joystick recule ou avance du même pas. La
radio reste accordée : le direct revient aussitôt. Changer de station, se mettre en veille ou un
réveil arrêtent le replay. Un téléphone qui joue passe devant ; le replay attend.

**Recherche par mots** (radio 0.8.0, module 0.7.0) : la loupe de l'écran Replay ouvre le clavier
tactile. Un ou plusieurs mots du titre d'une émission, sans souci des accents ni des majuscules ;
chaque mot peut n'être qu'un début. Les émissions trouvées s'ouvrent sur leurs épisodes. La
recherche porte sur la station du catalogue, celle qu'on écoutait.

**Émissions favorites** (radio 0.8.1, module 0.7.1) : l'écran des épisodes d'une émission a une
touche « ★ Favori » ; la touche ★ de l'écran Replay ouvre la liste des favorites, de toutes les
stations. La radio garde la liste (24 au plus) avec l'adresse de la page de chaque émission ; c'est
par cette adresse que le module redemande ses épisodes. Un module plus ancien ne donne pas cette
adresse : la touche « ★ Favori » n'apparaît pas.

**Émissions publiées seulement en M4A** (radio 0.11.0, module 0.9.0) : *Affaires sensibles*, la
plupart des chroniques et bien d'autres n'ont pas de MP3 dans l'API. Elles apparaissent quand même
dans les listes et s'écoutent comme les autres, après quelques secondes de plus au démarrage : le
module va chercher leur fichier par la page de la diffusion (§2, mesures du 24 décembre), et la radio
en décode l'AAC. Notice : [`MISE_A_JOUR_0.11.md`](MISE_A_JOUR_0.11.md).

FIP et Mouv' n'ont pas de grille dans l'API : pas de touche Replay.

## 2. Ce que Radio France propose

Mesuré avec la clé du projet sur l'Open API (`https://openapi.radiofrance.fr/v1/graphql`) :

| Demande | Résultat |
|---|---|
| France Inter, journée du 15 décembre | 93 diffusions, **51 réécoutables**, moins de 24 h après |
| Il y a 30 jours / 90 jours | 49 / 16 réécoutables |
| Temps de réponse | 3 à 30 s par tranche de 3 h, selon le nombre de diffusions |
| Fichiers | MP3 128 kbit/s, 44,1 kHz, accès à n'importe quel endroit du fichier |

Les journaux, la matinale, *La Terre au carré*, *Le 13/14* ou *Le téléphone sonne* y sont en MP3. Pas
*Affaires sensibles* ni la plupart des humoristes : l'API ne donne pour eux que l'adresse de leur page.
Jusqu'à la radio 0.10.0 ils manquaient donc à la liste, qui disait combien ; depuis la 0.11.0 le module
va chercher leur fichier, un M4A, par cette page.

Mesuré le 19 décembre 2026 :

| Demande | Résultat |
|---|---|
| *Affaires sensibles*, 40 dernières diffusions (18 jours) | **2** avec fichier (18 décembre, 27 novembre) |
| Recherche | l'API n'en a pas ; `shows(station)` rend les émissions par 100 : 1 517 pour France Inter, 16 demandes, 19 Ko chacune |
| Flux podcast public d'*Affaires sensibles* (`radiofrance-podcast.net/podcast09/podcast_<identifiant>.xml`) | 166 épisodes sur trois mois, dont 165 en AAC (M4A) et 1 en MP3 |
| Même flux pour *Le Masque et la Plume*, *La Terre au carré*, *Grand bien vous fasse* | 50 sur 51, 87 sur 89 et 37 sur 38 en M4A |
| Adresse de ce flux | absente de l'API (le champ `podcast` répond par une erreur) ; elle figure dans la page web de l'émission |
| « Mon petit France Inter » | absente de l'API ; flux en direct `icecast.radiofrance.fr/monpetitfranceinter-midfi.mp3`. **Corrigé le 24 décembre 2026** : cette ligne la disait absente du DAB+ aussi, à tort. Le balayage du projet du 27 octobre (`dab_test/stations.json`) la contient, sous le nom « MON PETIT INTER » (SId F24F, multiplex Métropolitain 2, canal 8B, comme France Inter) |

Mesuré de nouveau le 24 décembre 2026, après la question « pourquoi un seul épisode » :

| Demande | Résultat |
|---|---|
| *Affaires sensibles*, 100 dernières diffusions (deux mois) | **2** avec fichier MP3 (18 décembre, 27 novembre) ; les 20 premières, celles de la première page de la liste, n'en donnent qu'un |
| Les 98 autres | `podcastEpisode` vide, `isStreamable` vrai, et l'adresse de la page web de l'épisode (`url`) |
| Page web d'un épisode (388 Ko) | l'adresse du son y est, vers 12 Ko du début (`"contentUrl"` du bloc JSON-LD) : un seul fichier, en M4A |
| Ce fichier | AAC LC, 48 kHz, stéréo, 192 kbit/s ; 79 Mo pour 54 min ; table des trames (`moov`, 625 Ko) en tête du fichier ; le serveur accepte les demandes par plage d'octets |

Depuis la radio 0.10.0, la liste des épisodes dit combien de diffusions Radio France ne propose pas
(« … ne propose à la réécoute que 1 des 20 diffusions parcourues »), au-dessus de la touche
« Épisodes plus anciens ».

Même jour, une journée entière de France Inter (22 décembre) : 71 diffusions, dont 37 avec un MP3 par
l'API, 25 avec seulement leur page, 9 sans rien. **Les 25 pages donnent toutes un fichier M4A**,
entre 11 et 14 Ko du début de la page. Le site répond à n'importe quel client (y compris celui de
l'ESP32), renvoie de `franceinter.fr` à `radiofrance.fr`, et ses en-têtes tiennent en 1,1 Ko. C'est
ce que lisent la radio 0.11.0 et le module 0.9.0.

Mesuré une troisième fois le 24 décembre, après la question « pourquoi pas les 120 ? » :

| Demande | Résultat |
|---|---|
| *Affaires sensibles* par l'Open API, du 15 octobre au 23 décembre (50 jours d'antenne, 119 diffusions) | 74 diffusions avec un fichier ou une page ; **37 jours sur 50** ont leur émission. Les 13 autres sont des rediffusions : l'API ne leur donne rien |
| Les mêmes dates dans la liste du site | 88 diffusions avec une page ; **50 jours sur 50**. Les rediffusions y sont rattachées à la page de leur première diffusion (2022, 2024…), qui a son fichier M4A |
| Les 31 qui restent sans page | toutes le récit ou l'invité d'une émission dont l'intégrale a la sienne : avant la mi-novembre, seule l'intégrale a une page |
| Liste du site en données (`<page de l'émission>/__data.json`, puis `?p=2`…) | 35 à 60 Ko par page de 20, en 1,5 s ; 181 pages pour *Affaires sensibles*, jusqu'à 2012 ; avec `?p=1` ou au-delà de la dernière page, 73 octets qui renvoient à la page de l'émission |
| Heure de diffusion | la même, à la seconde, dans l'Open API (`published_date`) et sur le site (`startDate`) : c'est par elle que les deux listes se rapprochent |
| Journal de 7 h, journal de 7 h 30 | aucune page sur le site (un son, mais rien pour le prendre) ; 20 MP3 sur 20 par l'Open API |
| Journal de 8 h | une page et un M4A sur le site ; un MP3 par l'Open API |
| Météo, journal de 9 h | ni page sur le site, ni fichier par l'API |
| Adresses des émissions données par l'API | au nom de la station (`www.franceinter.fr/franceinter/podcasts/…`), qui renvoie à `www.radiofrance.fr` avec le même chemin |

C'est ce que lit le module 0.10.0 : la liste du site, complétée par celle de l'Open API
([`MISE_A_JOUR_MODULE_0.10.md`](MISE_A_JOUR_MODULE_0.10.md)).

« Mon petit France Inter » s'écoute en DAB+ (« MON PETIT INTER », sur le multiplex de France Inter),
et, depuis la radio 0.12.0 et le module 0.11.0, par le Wi-Fi comme toute radio en ligne
([`MISE_A_JOUR_0.12.md`](MISE_A_JOUR_0.12.md)).

**Conditions** : 1 000 demandes par jour. La demande de clé annonçait un seul appareil, un usage non
commercial, et des émissions lues sans être conservées. Le code s'y tient : rien n'est écrit en
mémoire permanente, et une journée déjà vue n'est pas redemandée (7 demandes par journée ouverte).
Une recherche coûte la lecture de la liste des émissions de la station, une fois par mise en marche
du module (16 demandes pour France Inter) ; les recherches suivantes n'en coûtent aucune.

## 3. Répartition entre les deux cartes

```
Radio France ──HTTPS──> ESP32 ──liaison SPI──> STM32 ──> haut-parleur
 (API, MP3)      Wi-Fi    │  listes (texte)      │  décodage MP3 (minimp3)
                          │  MP3 non décodé      └──> enceinte Bluetooth, par le chemin habituel
                          └─ Bluetooth en même temps
```

- **Modem** (`esp32/main/`) : `net.c` allume le Wi-Fi à la première demande et le coupe après
  2 minutes sans usage, ou en veille. `replay.c` interroge l'API et télécharge ; après une coupure
  il reprend le fichier au même octet. D'un fichier M4A, il lit la table (`m4a.c`) et envoie les
  trames AAC une à une, étiquetées en ADTS ; après une coupure il reprend à la même trame. Les adresses et la clé ne quittent pas le modem : la radio
  ne connaît que des numéros.
- **Liaison** (`btlink_proto.h`, `BL_FLAG_DATA`) : deux flux d'octets sans perte, à côté du son de
  l'enceinte. La radio demande chaque paquet, donc règle le débit ; un paquet perdu est renvoyé.
- **Radio** (`firmware/App/replay/`) : `rpplayer.c` garde jusqu'à 65 s d'avance et environ 3 min de
  ce qui vient d'être joué, dans 4 Mo de SDRAM. Un petit déplacement est donc immédiat. Le MP3 est
  décodé par minimp3, l'AAC par FAAD2, le décodeur du DAB+ (un seul des deux décodeurs AAC ouvert à
  la fois).

## 4. Wi-Fi et Bluetooth ensemble

L'ESP32 n'a qu'une radio 2,4 GHz, partagée dans le temps. Trois précautions :

1. **BTstack ne prévient pas la couche radio qu'un son Bluetooth circule**, contrairement à la pile
   d'Espressif (`bta_dm_main.c`). Sans ce signal, l'enceinte n'a pas la priorité sur le Wi-Fi.
   `net.c` le donne lui-même (`esp_coex_status_bit_set`).
2. Wi-Fi sur le cœur 1, Bluetooth sur le cœur 0, comme Espressif le conseille.
3. Les deux tampons de son du Bluetooth (64 Ko) passent en mémoire externe, pour laisser la mémoire
   interne au Wi-Fi.

Il reste 5,4 Ko d'IRAM libres (18 Ko avant) et 33 % de la zone d'application.

## 5. Installer

1. Charger les deux micrologiciels : modem 0.5.0 (supprimer `esp32/sdkconfig` avant de compiler),
   radio 0.5.0 ou plus. Les deux vont ensemble ; avec un seul des deux, tout marche sauf le replay.
2. Régler le réseau Wi-Fi sur l'écran de la radio : Réglages → Wi-Fi → « Choisir un réseau ». C'est
   le seul endroit où il se règle, et le même réseau sert aux mises à jour.
3. Donner la clé au modem : Réglages → Infos → « Mise à jour sans fil », ouvrir la page à l'adresse
   affichée, y coller la clé (« Clé Radio France, pour le replay »). La page dit si Radio France
   l'accepte. Sur table, par câble : `dab_test/.venv/bin/python tools/replay_key.py`, qui la lit
   dans `.radiofrance_local`, exclu de git, sans l'afficher.

## 6. Essais

Faits sur Mac (`make -C tests/replay`, simulateur) :

- canaux de données : 207 cas, jusqu'à 30 % de paquets perdus, aucun octet faux ;
- lecteur complet avec un vrai MP3 : lecture, pause, déplacements, fin, réseau coupé 50 s sans
  interruption du son, coupure définitive, Wi-Fi lent ;
- catalogue : ordre, tranches, reprise d'une journée interrompue, 30 journées de suite, changements
  d'heure ;
- demandes du modem envoyées telles quelles à la vraie API, réponses lues par son code ;
- recherche : comparaison des titres sans accents, pages de la liste des émissions, résultats au
  fil de l'eau, recherche gardée, interrompue, échouée puis refaite, module ancien qui ne la
  connaît pas ;
- réglage du Wi-Fi (`make -C tests/wifi`) : le code de la radio face à celui du modem, noms de 32
  octets et mots de passe de 64, espaces et signes compris, un message perdu à chaque place.

À vérifier sur les cartes :

- [ ] mémoire externe détectée sur l'Audio Kit qui sert de modem (`bt send RP STAT` : `ext` > 0), et
      mémoire interne restante pendant Wi-Fi + Bluetooth + HTTPS (`ram`) — jamais mesurée, et elle a
      manqué sur le poste le 26 décembre 2026 : [`MISE_A_JOUR_MODULE_0.14.1.md`](MISE_A_JOUR_MODULE_0.14.1.md) ;
      depuis, le module l'écrit dans le journal (lignes `memoire:`) ;
- [ ] enceinte reliée pendant un replay : trames de silence et retards dans les traces du modem ;
- [ ] erreurs DAB Wi-Fi allumé et éteint (`status`, compteurs AU et Reed-Solomon) ;
- [ ] téléphone qui joue, puis reprise du replay ;
- [ ] charge du STM32 (`tasks`, `perf`) et fluidité d'une longue liste ;
- [ ] mise à jour sans fil, dont le code Wi-Fi a été déplacé dans `net.c` ;
- [ ] recherche des réseaux et connexion depuis l'écran, Bluetooth allumé ; page de mise à jour
      servie sans point d'accès ; durée de la première recherche d'émissions.
