# Modem Bluetooth du radio-réveil (ESP32-Audio-Kit V2.2)

Micrologiciel de l'ESP32 qui donne le Bluetooth à la radio. L'ESP32 est l'esclave SPI du
STM32H747 : il reçoit ses commandes et lui renvoie des événements dans des paquets de 1 024
octets, dont le format est dans [`../firmware/App/bt/btlink_proto.h`](../firmware/App/bt/btlink_proto.h),
commun aux deux micrologiciels. L'étude et les résultats d'essai sont dans
[`../docs/BLUETOOTH_ESP32.md`](../docs/BLUETOOTH_ESP32.md), le câblage dans
[`../docs/cablage_essai_bluetooth.html`](../docs/cablage_essai_bluetooth.html).

Il tient en même temps un téléphone et une enceinte : il reçoit le son du téléphone (A2DP
récepteur) et le passe à la radio dans la zone PCM des paquets, il lit le morceau en cours
(AVRCP), et il envoie à l'enceinte (A2DP émetteur) le son que la radio lui passe dans l'autre
sens. Il va chercher les émissions en replay de Radio France par le Wi-Fi, Bluetooth allumé
([`../docs/REPLAY_WIFI.md`](../docs/REPLAY_WIFI.md)). Il porte aussi le mode mise à jour : Wi-Fi et page web pour mettre à jour sans fil le
modem lui-même et la radio.

La pile Bluetooth est [BTstack](https://github.com/bluekitchen/btstack) (BlueKitchen) : celle
d'ESP-IDF ne tient qu'un rôle A2DP à la fois. **Licence : BTstack est gratuite pour un usage
non commercial seulement** ; un produit vendu demande une licence BlueKitchen, ou le retour à
l'ancien modem sur la pile d'ESP-IDF (version 0.3.0, un seul rôle à la fois), retiré du dépôt le
18/12/2026 : `git show 3213a20:esp32/ancien_bluedroid/LISEZMOI.md` le retrouve, avec la marche à suivre.

## Compiler et programmer

ESP-IDF 5.5 (ici `~/esp/esp-idf-v5.5.6`) et BTstack, rangée à côté (`~/esp/btstack`, ou là où
pointe la variable `BTSTACK_ROOT`), à la version essayée :

```sh
git clone https://github.com/bluekitchen/btstack ~/esp/btstack
git -C ~/esp/btstack checkout 8084741        # 2 décembre 2026
```

```sh
. ~/esp/esp-idf-v5.5.6/export.sh
idf.py build
idf.py -p /dev/cu.usbserial-0001 -b 460800 flash    # 921 600 bauds échoue sur cette carte
idf.py -p /dev/cu.usbserial-0001 monitor            # traces ; ouvrir le port redémarre l'ESP32
```

La radio doit être éveillée (`lp off` sur sa console) : en veille elle tient RST à la masse, et
l'ESP32 ne répond ni à `flash` ni à `monitor`.

Après un changement de `sdkconfig.defaults` (la version 0.5.0 active la mémoire externe, sans
laquelle il n'y a pas de replay), supprimer `sdkconfig` avant de compiler : il garde sinon les
anciens réglages.

## Organisation

```
main/main.c    démarrage, boucle des commandes reçues de la radio
main/link.c    esclave SPI, paquets, signal PRÊT, détection du câblage, mesure des broches
main/bt.c      Bluetooth (BTstack, dans sa propre tâche) : téléphone (A2DP récepteur, AVRCP),
               enceinte (A2DP émetteur, encodage SBC), recherche d'appareils, appairage
main/avdtp_garde.c  garde posée devant l'accepteur AVDTP de BTstack, qui confond les deux appareils quand
               l'un vise le point de flux que l'autre occupe (détournement à l'édition de liens, option --wrap ;
               essayé sur Mac avec le vrai bt.c et les vraies couches A2DP/AVDTP : make -C ../tests/btduo)
main/audio.c   deux tampons de son : téléphone → radio, radio → enceinte
components/btstack_config   configuration de BTstack (btstack_config.h)
main/net.c     Wi-Fi : réseau de la maison, allumage à la demande, priorité au son Bluetooth
main/replay.c  replay : demandes à l'API, téléchargement des émissions ; rpapi.c en lit les réponses
               et la page d'une diffusion ; m4a.c lit les fichiers M4A (trames AAC envoyées en ADTS)
main/wradio.c  radios en ligne : demande à l'annuaire radio-browser.info et lecture de sa réponse, genre d'un
               flux en direct, titres glissés dans le flux (code portable ; l'écoute elle-même est dans replay.c)
main/chan.c    canaux de données sans perte vers la radio (listes, MP3)
main/update.c  mode mise à jour : Wi-Fi, serveur web, écriture de la nouvelle version, relais vers la radio
main/majnet.c  mise à jour depuis GitHub : lit la dernière version publiée et en télécharge les fichiers
main/majfiche.c  sa fiche signée : lecture, contrôle de la signature (clé publique : maj_cle.pem)
main/bug.c     déclarer un bug : le titre vient de la radio, le module en fait un ticket GitHub avec l'état et
               le journal du poste ; jeton d'accès gardé en NVS (bug.h)
main/bugcat.c  sa logique : assemblage du titre, texte du ticket (JSON), choix et masquage des lignes du
               journal (code portable, essayé sur Mac : make -C ../tests/bug)
main/trial.c   mise à l'essai d'une version reçue (logique seule, essayée sur Mac : make -C ../tests/modem)
main/board.c   codec audio de la carte (ES8388), par son bus I2C interne (IO33, IO32) : mis en veille au
               démarrage depuis la version 0.6.0 ; depuis la 0.18.0, son entrée est réveillée le temps
               d'une écoute par les micros (essayé sur Mac face à un codec simulé : make -C ../tests/codec)
main/micro.c   écoute des bips de synchronisation d'une enceinte par les micros de la carte : I2S à 16 kHz
               (IO0, IO27, IO25, IO35), messages « MIC », dernière écoute gardée pour la page
main/ecoute.c  ce que cette écoute contient : arrivée du bip du poste, puis de celui de l'enceinte
               (essayé sur Mac avec les vrais bips de la radio : make -C ../tests/micro)
main/page.html page web du mode mise à jour
partitions.csv deux zones d'application, pour revenir à l'ancienne version si la nouvelle ne démarre pas
```

Au démarrage, `link.c` mesure le temps de basculement d'IO19 et d'IO22, puis attend que la radio
lance un échange pour savoir quel câblage est branché (A : barrette 2×7 ; B : connecteur P1). Le
choix peut être figé par `idf.py menuconfig`, menu « Liaison avec le radio-réveil ».

## Commandes reçues de la radio

Envoyées depuis la console de la radio par `bt send <commande>`. Chaque réponse est un événement,
affiché par la radio précédé de « ← ».

| Commande | Réponse | Effet |
|---|---|---|
| `HELLO` | `HELLO bt_modem <version> cablage <A ou B>` | présentation ; la radio l'envoie dès que la liaison est établie |
| (aucune) | `PROBE us <broche>:<µs> …` | envoyé une seule fois, quand le module établit la liaison après son démarrage. La radio y reconnaît un module qui a redémarré, donc qui a oublié les numéros d'émissions qu'il avait donnés : un `HELLO` sans `PROBE` avant lui vient d'une liaison qui a seulement sauté (0,2 s à chaque démarrage du Wi-Fi), et les listes du replay restent valables |
| `PING` | `PONG` | |
| `BT ON` / `BT OFF` | `BT ON <nom>` / `BT OFF` | allume ou coupe le Bluetooth ; allumé, l'ESP32 est visible sous ce nom |
| `SCAN ON` / `SCAN OFF` | `SCAN ON`, puis `FOUND <adresse> <niveau> <nom>` par appareil audio | recherche d'appareils audio (casques, enceintes), relancée jusqu'à `SCAN OFF` |
| `MODE` | `MODE DUAL`, puis l'état de l'enceinte (`SPK ON`, `SPK CONNECTING`, `SPK WAIT` ou `SPK OFF`, `SPK NAME`, et `SPK VOL` si l'enceinte est à un volume connu) et du téléphone (`SINK ON`, `SINK NAME`, `META …`, `SINK PLAY`/`PAUSE`, ou `SINK OFF`) | état complet ; la radio le demande quand la liaison s'établit |
| `SPK CONNECT <adresse> <nom>` | `SPK CONNECTING`, puis `SPK CFG`, `SPK ON` et `SPK NAME`, ou `SPK FAIL <cause>` (`SPK FAIL BUSY` : elle sert un autre appareil) | se connecte à l'enceinte, sans lâcher le téléphone (3 essais, à 4 puis 8 s). Reliée une fois, elle est gardée en NVS : rappelée au démarrage, et chaque minute tant qu'elle manque (`SPK WAIT`), sauf pendant que le téléphone joue. Redemandée pendant qu'elle manque (touche « Réessayer » de la radio), elle est rappelée tout de suite et reste gardée. Une enceinte gardée qui rappelle le poste d'elle-même est reprise sur sa propre liaison (`SPK CONNECTING`, puis `SPK ON`). `<cause>`, deux chiffres hexadécimaux, depuis la version 0.12.0 : un code de BTstack (`04` pas de réponse à l'appel, `39` son récepteur est déjà pris, `05`/`06`/`66` appairage refusé, `82` pas de service audio…), `A0` + la demande AVDTP qu'elle a refusée (`A3` : notre configuration), `F1` : reliée, mais flux jamais ouvert en 25 s. Une seconde et demie après `SPK ON`, le module met le volume propre de l'enceinte à son maximum (volume absolu d'AVRCP, une fois par liaison) et dit ce qu'elle a pris : `SPK VOL <0 à 127>` (version 0.17.1), trois fois à 5 s d'intervalle ; rien si elle ne se laisse pas régler |
| `SPK OFF` | `SPK OFF` | lâche et oublie l'enceinte |
| `SINK DISCONNECT` | `SINK OFF` | déconnecte le téléphone (« Revenir à la radio ») |
| `AVRC PLAY` / `PAUSE` / `NEXT` / `PREV` | — | commande le lecteur du téléphone |
| `STAT` | `STAT bt=<0/1> spk=<0 libre, 1 connexion, 2 reliée> tel=<0/1> scan=<0/1> tas=<octets libres> g=<demandes d'un appareil visant le point de flux de l'autre, voir avdtp_garde.c>` | |
| `UPDATE ON <clé>` | `UPDATE V2`, puis `UPDATE STA <adresse>` (ou `UPDATE STA ECHEC`, ou `UPDATE NOWIFI`) | mode mise à jour : le modem redémarre sans Bluetooth et rejoint le réseau de la maison ; il n'ouvre pas de point d'accès. `UPDATE NOWIFI` : aucun réseau réglé ; `ECHEC` : réseau injoignable, nouvel essai toutes les 15 s. Il envoie aussi `UPDATE AP <nom> <adresse>` pour les radios d'avant la 0.8.0, qui n'affichent l'adresse qu'après cette annonce ; les radios récentes n'en tiennent pas compte après `UPDATE V2` |
| `UPDATE OFF` | `UPDATE OFF` | le modem redémarre et revient au Bluetooth |
| — | `UPDATE TRIAL <version>`, puis `UPDATE MODEM OK <version>` ou `UPDATE MODEM REFUSED` | version du modem reçue à l'instant, à l'essai ; confirmée (elle a retrouvé GitHub, ou la page a été rouverte avec la clé) ; ou l'ancienne est revenue |
| `MAJ CHECK` | `MAJ R <version> <taille>`, `MAJ M <version> <taille>`, `MAJ N= <note>`, `MAJ N+ <suite>`, puis `MAJ OK` | versions de la radio et du module publiées sur GitHub, fiche vérifiée |
| `MAJ GET M` | `MAJ P <pour cent>`, puis `MAJ DONE M` | mode mise à jour lancé : installe la version publiée du module, qui redémarre à l'essai |
| `MAJ GET R <version en place>` | les messages `FILE …` | mode mise à jour lancé : passe à la radio sa version publiée |
| — | `MAJ ERR <cause>` | `NOWIFI`, `WIFI`, `NET` (GitHub), `NONE` (rien de publié), `FICHE`, `SIGN`, `OLD` (pas plus récente), `FILE`, `RADIO`, `BUSY`, `MODE` |
| `UPDATE REVERT` | `UPDATE REVERT OK` | mode lancé : le modem reprend la version de son autre zone, à l'essai |
| — | `ERR UPDATE <cause>`, `UPDATE WARN chargeur sans retour`, `ERR NVS`, `ERR BT arrets repetes` | mode impossible à démarrer ; chargeur flashé sans retour arrière ; mémoire des réglages inutilisable ; Bluetooth laissé éteint après trois arrêts sur erreur |
| `RP KEY <clé>`, `RP KEY -` | `RP KEY OK` | garde en NVS la clé de l'Open API de Radio France, ou l'oublie ; `tools/replay_key.py` l'envoie sans l'afficher |
| `RP DAY <station> <début> <heures> <flux>` | liste (voir plus bas) | diffusions réécoutables commencées dans la tranche ; station : nom de l'API (`FRANCEINTER`) ; début en secondes UTC |
| `RP SHOW <n°> <suite ou -> <flux>` | liste | épisodes de l'émission à laquelle appartient la diffusion n°, 20 par demande. La suite est celle que la liste précédente a rendue, sans que la radio ait à la comprendre : une suite de l'Open API, ou « `#N` » pour la page N de la liste du site |
| `RP CAP <n>` | | ce que la radio sait lire : `1` = l'AAC (radio 0.11.0 ou plus). Les diffusions dont l'API ne donne que la page web lui sont alors proposées aussi ; sans ce mot, elles restent comptées « sans fichier ». À redire après chaque redémarrage du module |
| `RP PLAY <n°> <seconde> <flux>` | `RP INFO <flux> <octets> <octets/s> [A]`, puis le son ; ou `RP ERR <flux> <code>` | télécharge la diffusion à partir de cette seconde. Sans `A` : le fichier MP3 tel quel. Avec `A` : les trames AAC d'un fichier M4A, chacune derrière un en-tête ADTS de 7 octets (`m4a.c`) ; `<octets>` et `<octets/s>` décrivent ce flux-là |
| `RP STOP`, `RP OFF` | `NET OFF` si le Wi-Fi était allumé | arrête l'écoute ; `RP OFF` (veille) coupe aussi le Wi-Fi |
| `RP STAT` | `RP STAT cle=<0/1> api=<demandes> ram=<octets> ext=<octets>` | |
| `WSTAT` | `WCFG 1 <nom>` ou `WCFG 0`, `WKEY <0/1>`, puis `NET STA <adresse>` ou `NET OFF` | réseau enregistré, clé de l'Open API présente, état du Wi-Fi |
| `WSCAN` | `WFOUND <dBm> <0/1 mot de passe> <nom>` par réseau, puis `WSCAN END <nombre>` ; `WSCAN ERR` | réseaux à portée, du plus fort au plus faible, 16 au plus. Allume le Wi-Fi au besoin |
| `WSET S <nom>`, `WSET P <morceau>`…, `WSET GO <n> <p> <crc>` | `WSET OK` puis `WCFG 1 <nom>`, ou `WSET ERR <cause>` ; ensuite comme `WJOIN` | enregistre le réseau choisi sur l'écran de la radio. Nom et mot de passe partent en plusieurs messages (`wcfg.h`) ; longueurs et CRC font refuser un envoi dont un message s'est perdu |
| `WSET -` | `WSET OK`, `WCFG 0` | oublie le réseau |
| `WJOIN` | `WJOIN OK <adresse>` ou `WJOIN FAIL <PASS, ABSENT, AUTRE ou AUCUN>` | essaie le réseau enregistré (30 s au plus) |
| `BUG T <début>`, `BUG + <suite>`…, puis `BUG GO <longueur> <crc>` | `BUG OK`, puis `BUG P WIFI`, `BUG P JOURNAL`, `BUG P ENVOI`, `BUG P SUITE <k> <n>`, et `BUG DONE <numéro> <messages>` ; ou `BUG ERR <cause>` | déclare un bug (0.15.0) : crée dans le dépôt GitHub du poste un ticket qui porte ce titre, l'état du poste et les 56 derniers Ko de son journal, puis jusqu'à trois commentaires pour les 180 Ko d'avant ; le titre arrive en morceaux de 40 octets, contrôlé par sa longueur et un CRC-16. Causes : `INCOMPLET` (un morceau s'est perdu, à renvoyer), `TITRE`, `BUSY`, `MEM`, `JETON` (pas de jeton GitHub : il se colle dans la page), `NOWIFI`, `WIFI`, `NET`, `REFUS` (jeton refusé), `DROIT` (jeton sans la permission), `GITHUB <statut>` |
| `RP FQ <mots>` puis `RP FIND <station> <flux>` | liste (voir plus bas) | émissions de la station dont le titre contient ces mots. L'API n'a pas de recherche : le modem lit la liste des émissions (cent par demande) et la garde tant qu'il reste allumé |
| `RP U= <morceau>`, `RP U+ <morceau>`…, puis `RP SHOWU <longueur> <suite ou -> <flux>` | liste | épisodes de l'émission désignée par l'adresse de sa page (émission favorite, gardée par la radio). L'adresse part par morceaux de 40 caractères ; si sa longueur n'est pas celle annoncée, la liste répond `E GONE` |
| `RP FQ <mots>` puis `RP WFIND <flux>` | liste de stations (voir plus bas) | radios en ligne de l'annuaire radio-browser.info dont le nom contient ces mots, les plus écoutées d'abord ; depuis la version 0.11.0 |
| `RP WTOP <pays> <flux>` | liste de stations | les radios en ligne les plus écoutées d'un pays (deux lettres : `FR`) |
| `RP W= <morceau>`, `RP W+ <morceau>`…, puis `RP WPLAY <longueur> <flux>` | `RP INFO <flux> 0 <octets/s> [A]`, puis le son ; `RP T= <flux> <début>`, `RP T+ <flux> <suite>`…, `RP T. <flux> <longueur>` à chaque nouveau titre ; ou `RP ERR <flux> <code>` | écoute le flux en direct de cette adresse (200 caractères au plus, donnés par morceaux de 40). `0` octet : le flux n'a pas de fin. `<octets/s>` vaut 0 quand le débit n'est pas connu. Sans `A` : du MP3 ; avec `A` : de l'AAC en trames ADTS, tel que le serveur l'envoie. Si la longueur de l'adresse n'est pas celle annoncée : `RP ERR <flux> GONE`, et la radio la redonne |

Les listes du replay passent par le canal de données n° 1, en texte, une ligne par diffusion,
champs séparés par des tabulations : `I n° début durée épisodes? émission titre`, puis
`N <diffusions sans fichier> <suite>` ou `E <code>`. Une liste d'épisodes commence par
`U <adresse de la page de l'émission>`. Une recherche rend `S n° titre` par émission
trouvée, `P <émissions passées en revue>` après chaque page lue, puis `N 0 <+ s'il y en avait plus de 60>`.
Codes d'erreur : `NOKEY`, `KEY` (refusée),
`QUOTA`, `NOWIFI` (aucun réseau enregistré), `WIFI` (injoignable), `API`, `GONE` (numéro oublié),
`FILE`, `MEM` (pas de mémoire externe), `NOAUDIO` (la page de la diffusion n'a pas de fichier audio),
`FORMAT` (fichier M4A illisible, ou d'un autre codec que l'AAC LC).

**Radios en ligne** (version 0.11.0). Une liste de stations passe par le même canal n° 1 : `W codec débit pays nom
adresse` par station (codec `M` pour le MP3, `A` pour l'AAC ; débit en kbit/s, 0 s'il est inconnu), puis
`N <stations écartées> <+ s'il y en avait plus de 60>` ou `E <code>`. L'annuaire rend 200 stations par
demande (250 Ko de JSON) : la réponse est lue au fil de son arrivée (`wradio_parse_feed`), jamais
gardée. Sont écartées et comptées les stations que le poste ne sait pas lire : flux HLS, Ogg, codec
inconnu, adresse de 200 caractères ou plus ; une même adresse n'est rendue qu'une fois. Trois serveurs de
rechange sont essayés si le premier ne répond pas ; code d'erreur `DIR` quand aucun ne répond.

À l'écoute, le module demande le flux avec `Icy-MetaData: 1`, suit les redirections, regarde le type
annoncé puis les quatre premiers kilo-octets (trois trames qui s'enchaînent : c'est le début du flux
qui fait foi, les serveurs annonçant parfois un type faux), et envoie le son tel quel, débarrassé des
titres que le serveur y glisse. Le flux n'a ni taille ni fin : c'est la radio qui règle le débit en
demandant chaque paquet. Quand elle n'en demande plus (pause), le serveur finit par raccrocher ; le
module rouvre alors le flux, qui reprend au direct. Six connexions de suite sans rien recevoir, ou une
réponse 4xx : `RP ERR <flux> FILE`. Liste de lecture, HLS, Ogg, page web, MPEG couche II (servi sous
le même type que le MP3, mais que la radio ne décode pas) : `RP ERR <flux> FORMAT`. Le Wi-Fi est
redemandé à chaque reprise, au cas où il aurait renoncé pendant une coupure. Un
serveur qui répond « ICY 200 OK » à la place de « HTTP/1.x 200 OK » (vieux SHOUTcast) n'est pas compris
par le client HTTP d'ESP-IDF : `FILE` aussi. Essais : `tests/replay` (`test_wradio`, et `make web` face
aux vrais serveurs) et `tests/wrqemu` (ce code sur un ESP32 émulé, face à l'annuaire et à de vraies
stations).

**Épisodes d'une émission : deux sources.** Pour une radio qui lit l'AAC (`RP CAP 1`), la liste des
épisodes vient du site de Radio France, complétée par l'Open API. Le site sert cette liste en données
(« `<page de l'émission>/__data.json` », puis « `…?p=2` »…, 50 Ko par page de 20), dans un format à
plat où chaque objet donne le rang de ses valeurs dans un même tableau. Il a tous les épisodes qui
ont une page, rediffusions comprises (rattachées à la page de leur première diffusion), depuis le
début de l'émission. L'API, elle, donne en MP3 des émissions sans page sur le site (le journal de
7 h). À la première page, le modem interroge l'API ; si elle donne tout en MP3 il s'en tient à elle
(la suite qu'il rend est alors la sienne). Sinon il lit le site, y reporte les MP3 de l'API pour les
mêmes diffusions (même heure, à la seconde), et rend cette liste, suite « `#2` », sauf si l'émission
vit sur l'API (liste de l'API plus fournie, surtout en MP3, ou plus d'un épisode sur cinq qui n'a
de fichier que par elle : `rpapi_rows_pick`) ; les pages « `#N` » ne viennent que du site. Toute
réponse est regardée avant d'être lue : 32 niveaux d'emboîtement et 12 000 valeurs au plus. Un épisode qui a un son mais
pas de page n'est pas compté « sans fichier » s'il tient tout entier dans un épisode proposé de la
même page (le récit et l'invité d'une émission dont l'intégrale est là). Si le site ne répond pas ou
change de forme, la première page est celle de l'API. Code : `rpapi_site_*`, `rpapi_rows_*`
(`rpapi.c`), `show_job` (`replay.c`).

**Diffusions sans MP3.** L'Open API ne donne le fichier MP3 que d'une partie des diffusions ; pour les
autres (*Affaires sensibles*, la plupart des chroniques) elle donne seulement l'adresse de leur page
sur le site de Radio France. Le modem lit alors cette page jusqu'à l'adresse du fichier (`"contentUrl"`
du bloc JSON-LD, dans les 15 premiers kilo-octets), le plus souvent un M4A. D'un M4A il télécharge la
table (`moov`, 190 octets par seconde d'émission, 2 Mo au plus), en garde la taille de chaque trame
(2 octets par trame, en mémoire externe, le temps de l'écoute), puis demande les trames par plages
d'octets. Essais : `tests/replay` (lecture du M4A comparée à ffmpeg, page, API) et `tests/rpqemu`
(ce code sur un ESP32 émulé, face aux vrais serveurs).

## Mettre à jour sans fil

Sur la radio : Réglages → Infos → « Mise à jour sans fil » (ou `update on` sur sa console). Le
modem rejoint le réseau de la maison, réglé dans Réglages → Wi-Fi, et la radio affiche l'adresse de
sa page et la clé de la session. Il n'ouvre plus de réseau à lui. La même page reçoit la clé de
l'Open API de Radio France (`POST /rpkey`, le corps est la clé). Depuis ce réseau :

```sh
curl -H "X-Update-Key: <clé>" --data-binary @build/bt_modem.bin http://<adresse>/esp32
curl -H "X-Update-Key: <clé>" --data-binary @../firmware/build/radio_reveil.bin http://<adresse>/radio
```

Depuis le module 0.8.0 et la radio 0.9.0, le poste va aussi chercher ses versions sur GitHub, sans
ordinateur : [`../docs/MISE_A_JOUR_0.9.md`](../docs/MISE_A_JOUR_0.9.md). Le téléchargement s'essaie sur
un ESP32 émulé : [`../tests/majqemu`](../tests/majqemu/README.md).

Détail et mesures : [`../docs/BLUETOOTH_ESP32.md`](../docs/BLUETOOTH_ESP32.md), §10.

Une carte qui n'a jamais porté le modem (seconde carte, le 18/12/2026) : relever d'abord ce
qu'elle contient, la copier, l'effacer, puis `flash`. Les lectures ne passent qu'à 230 400 bauds
sur ce pont USB-série, les écritures à 460 800 :

```sh
esptool.py -p /dev/cu.usbserial-0001 -b 230400 read_flash 0 0x400000 ../outputs/esp32_XXXX_flash_avant_AAAA-MM-JJ.bin
esptool.py -p /dev/cu.usbserial-0001 -b 460800 erase_flash
idf.py -p /dev/cu.usbserial-0001 -b 460800 flash
```

Une carte qui porte déjà le modem se met à jour par `flash` seul, sans `erase_flash` : appairages
et réseau Wi-Fi sont gardés (fait le 18/12/2026 sur la première carte, 0.4.0 vers 0.5.0).

Une carte effacée repart sans appairage, sans réseau Wi-Fi et sans clé de replay : à refaire depuis la radio
(écran Bluetooth, page de mise à jour ou commande `WIFI`, `tools/replay_key.py`).

## Revenir au micrologiciel précédent

La mémoire flash de chaque carte a été copiée avant son premier chargement (4 Mo, fichiers gardés
hors du dépôt : ceux des cartes MAPA contiennent leurs réglages) :

- première carte (adresse finissant par 1a:98, micrologiciel MAPA à l'origine) :
  `../outputs/esp32_audiokit_sauvegarde_2026-12-07.bin` ; son état en modem 0.4.0, appairages et
  réseau Wi-Fi compris, juste avant le passage en 0.5.0 :
  `../outputs/esp32_1a98_flash_avant_2026-12-18.bin` ;
- carte à l'adresse finissant par 4a:98 (nœud MAPA, modem depuis le 18/12/2026) :
  `../outputs/esp32_4a98_flash_avant_2026-12-18.bin` ;
- carte à l'adresse finissant par cc:d8 (neuve, démonstration d'usine `play_mp3`, modem depuis le
  18/12/2026) : `../outputs/esp32_ccd8_flash_avant_2026-12-18.bin`.

```sh
esptool.py -p /dev/cu.usbserial-0001 -b 460800 write_flash 0 ../outputs/esp32_4a98_flash_avant_2026-12-18.bin
```

## Traces

`idf.py monitor` montre, toutes les 5 s pendant que l'enceinte est reliée, le son qui lui part
(« enceinte : 44 100 trames/s, … dont silence …, tampon … ») et, pendant que le téléphone joue,
celui qui en arrive. Les traces d'information de BTstack restent coupées
(`components/btstack_config/include/btstack_config.h`) : chaque ligne bloque la pile le temps
de passer sur la console série, et le son en souffrait.
