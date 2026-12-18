# Replay des émissions de Radio France par le Wi-Fi

Écrit le 16 décembre 2026. **Essayé sur Mac seulement** : les deux cartes n'étaient pas branchées.
Ce qui reste à vérifier dessus est au §6.

## 1. Ce que l'on fait à l'écran

En écoutant le direct de France Inter, France Culture, France Musique, franceinfo ou d'une antenne
d'« ici », une touche **Replay** apparaît sous le programme. Elle ouvre les émissions du jour, la
plus récente d'abord ; les flèches remontent jusqu'à 30 jours. Toucher une ligne lance l'émission ;
la touche à droite de la ligne montre les épisodes passés de cette émission, plus loin que 30 jours.

Pendant l'écoute, l'écran radio montre l'émission, un curseur de position, −30 s, +30 s, la liste
et « Revenir au direct ». La pause reste à sa place, et le joystick recule ou avance de 30 s. La
radio reste accordée : le direct revient aussitôt. Changer de station, se mettre en veille ou un
réveil arrêtent le replay. Un téléphone qui joue passe devant ; le replay attend.

FIP et Mouv' n'ont pas de grille dans l'API : pas de touche Replay.

## 2. Ce que Radio France propose

Mesuré avec la clé du projet sur l'Open API (`https://openapi.radiofrance.fr/v1/graphql`) :

| Demande | Résultat |
|---|---|
| France Inter, journée du 15 décembre | 93 diffusions, **51 réécoutables**, moins de 24 h après |
| Il y a 30 jours / 90 jours | 49 / 16 réécoutables |
| Temps de réponse | 3 à 30 s par tranche de 3 h, selon le nombre de diffusions |
| Fichiers | MP3 128 kbit/s, 44,1 kHz, accès à n'importe quel endroit du fichier |

Les journaux, la matinale, *La Terre au carré*, *Le 13/14* ou *Le téléphone sonne* y sont. Pas
*Affaires sensibles* ni la plupart des humoristes : Radio France les garde pour son application. La
liste indique combien de diffusions manquent.

**Conditions** : 1 000 demandes par jour. La demande de clé annonçait un seul appareil, un usage non
commercial, et des émissions lues sans être conservées. Le code s'y tient : rien n'est écrit en
mémoire permanente, et une journée déjà vue n'est pas redemandée (7 demandes par journée ouverte).

## 3. Répartition entre les deux cartes

```
Radio France ──HTTPS──> ESP32 ──liaison SPI──> STM32 ──> haut-parleur
 (API, MP3)      Wi-Fi    │  listes (texte)      │  décodage MP3 (minimp3)
                          │  MP3 non décodé      └──> enceinte Bluetooth, par le chemin habituel
                          └─ Bluetooth en même temps
```

- **Modem** (`esp32/main/`) : `net.c` allume le Wi-Fi à la première demande et le coupe après
  2 minutes sans usage, ou en veille. `replay.c` interroge l'API et télécharge ; après une coupure
  il reprend le fichier au même octet. Les adresses et la clé ne quittent pas le modem : la radio
  ne connaît que des numéros.
- **Liaison** (`btlink_proto.h`, `BL_FLAG_DATA`) : deux flux d'octets sans perte, à côté du son de
  l'enceinte. La radio demande chaque paquet, donc règle le débit ; un paquet perdu est renvoyé.
- **Radio** (`firmware/App/replay/`) : `rpplayer.c` garde jusqu'à 65 s d'avance et environ 3 min de
  ce qui vient d'être joué, dans 4 Mo de SDRAM. Un petit déplacement est donc immédiat.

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
2. Donner la clé au modem, poste allumé : `dab_test/.venv/bin/python tools/replay_key.py`. Elle est
   lue dans `.radiofrance_local`, exclu de git, et ne s'affiche pas.
3. Le réseau Wi-Fi est celui déjà enregistré pour les mises à jour.

## 6. Essais

Faits sur Mac (`make -C tests/replay`, simulateur) :

- canaux de données : 207 cas, jusqu'à 30 % de paquets perdus, aucun octet faux ;
- lecteur complet avec un vrai MP3 : lecture, pause, déplacements, fin, réseau coupé 50 s sans
  interruption du son, coupure définitive, Wi-Fi lent ;
- catalogue : ordre, tranches, reprise d'une journée interrompue, 30 journées de suite, changements
  d'heure ;
- demandes du modem envoyées telles quelles à la vraie API, réponses lues par son code.

À vérifier sur les cartes :

- [ ] mémoire externe détectée sur l'Audio Kit qui sert de modem (`bt send RP STAT` : `ext` > 0), et
      mémoire interne restante pendant Wi-Fi + Bluetooth + HTTPS (`ram`) ;
- [ ] enceinte reliée pendant un replay : trames de silence et retards dans les traces du modem ;
- [ ] erreurs DAB Wi-Fi allumé et éteint (`status`, compteurs AU et Reed-Solomon) ;
- [ ] téléphone qui joue, puis reprise du replay ;
- [ ] charge du STM32 (`tasks`, `perf`) et fluidité d'une longue liste ;
- [ ] mise à jour sans fil, dont le code Wi-Fi a été déplacé dans `net.c`.
