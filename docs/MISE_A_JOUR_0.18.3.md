# Radio 0.18.3 : allumage et extinction en douceur, trois notes au changement d'écoute, musiques du réveil gardées

27 décembre 2026. La radio seule change ; le module reste en 0.17.2.

## Ce qui change

### Le son monte à l'allumage, descend à l'extinction

- **Allumage** : le son n'arrive plus d'un coup. Il monte en un peu plus d'une seconde, à partir du premier son
  qui sort (l'accord de la station prend une à trois secondes : la montée ne commence pas avant).
- **Extinction** : le son descend en moins d'une seconde, puis la radio s'arrête. L'écran passe à la veille tout
  de suite.

Ce qui ne change pas : un réveil garde sa propre montée, réglée dans le réveil ; l'arrêt d'un réveil, et
l'arrêt complet (appui long), sont immédiats. Si le téléphone joue sur le poste, rien ne l'interrompt : pas de
montée quand on allume, pas de descente quand on éteint, il continue de jouer poste en veille. Rallumé pendant
la descente, le poste reprend là où il en était, sans refaire l'accord.

### L'éclairage de l'écran aussi

L'éclairage monte et descend par paliers au lieu de sauter : à l'allumage, à l'extinction, quand un toucher le
relève en veille, quand il retombe vingt secondes après. Un peu plus d'une demi-seconde de l'écran éteint au
plein éclairage. Le curseur de réglage de l'éclairage, lui, répond toujours tout de suite.

### Trois notes de cloche quand l'écoute change

- **Montantes** (sol, si, ré) : l'écoute passe à une émission en replay, ou au téléphone en Bluetooth.
- **Descendantes** (ré, si, sol) : retour à la radio, quand l'émission est finie ou que le téléphone s'arrête.

Elles sont douces, durent une seconde et demie, et se jouent au volume de l'écoute, dans le poste et dans
l'enceinte Bluetooth si elle est reliée (quand elle joue seule, à sa pente de volume à elle). Le programme baisse
un peu pendant qu'elles sonnent.

Quand elles ne sonnent pas :

- entre le DAB+ et une radio en ligne : les deux sont du direct, on passe de l'une à l'autre par les touches ;
- pour le son d'une notification du téléphone : il doit jouer depuis une seconde et demie ;
- quand on allume ou qu'on éteint le poste, quand un réveil sonne ou s'arrête ;
- pendant que le minuteur sonne ou qu'une sonnerie est à l'essai, pendant une mesure au micro, et volume à
  zéro.

Pour l'instant elles ne se désactivent pas : un réglage peut être ajouté si elles gênent.

Limite connue : avec une enceinte Bluetooth qui joue seule et dont le poste n'a pas pu régler le volume, les
notes sont plus faibles que le programme, surtout à bas volume (une vingtaine de décibels en dessous à
volume 10).

### Les musiques déposées pour le réveil restent choisies

Défaut trouvé en relisant, présent depuis la radio 0.14.0 : un son déposé par la page (MP3), choisi pour un
réveil ou pour le minuteur, redevenait « Réveil à cloches » ou « Carillon doux » deux secondes plus tard, à
l'écriture des réglages, et de nouveau à chaque démarrage. Les réglages ne reconnaissaient que les sonneries du
poste. Ils gardent maintenant aussi les sons déposés. **Les réveils qui devaient jouer une musique sont à
régler de nouveau** : leur choix a été perdu.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| Les deux signaux de trois notes (résonateurs de cloche, une seule fois) | `firmware/App/audio/tones.c` |
| Montée et descente du son, sans toucher au volume réglé | `firmware/App/radio/radio.c` (`radio_soft_start`, `radio_fade_out`) |
| Quand monter, descendre, sonner ; éclairage par paliers | `firmware/App/app/app.c` |
| Numéros de sonnerie acceptés dans les réglages | `firmware/App/storage/settings.c` |

L'extinction se fait en deux temps : le son descend, puis l'arrêt est donné, une seconde après le geste. Un
réveil ou son pré-démarrage qui tombe dans cette seconde fait d'abord l'arrêt, puis part comme d'habitude ; la
remise à l'heure par le DAB+ attend la fin ; un rallumage annule la descente. Ce qui attendait encore d'être joué
est jeté au moment de l'arrêt, pour ne pas ressortir après le fondu. Si l'arrêt ne venait jamais, le son
reviendrait de lui-même au bout de trois secondes : le poste ne peut pas rester muet.

L'éclairage ne va par paliers que tant que la carte tourne : une fois la basse consommation demandée (elle ne se
réveille plus qu'un instant toutes les quinze secondes), un changement de niveau s'applique d'un coup, et la
basse consommation attend la fin d'un fondu en cours.

## Essais

Sur ordinateur seulement :

- tests de logique de l'application (`sim`, `ctest`) : allumage, extinction, rallumage pendant la descente, réveil
  et pré-démarrage pendant la descente, remise à l'heure due à ce moment-là, arrêt complet, téléphone qui joue ;
  les notes dans chaque cas de la liste ci-dessus ; l'éclairage palier par palier ; les sons déposés gardés.
- une relecture indépendante a trouvé un défaut sérieux avant publication (extinction au moment d'une remise à
  l'heure : la radio serait restée allumée en veille), corrigé et couvert par un essai, ainsi que le défaut des
  musiques du réveil.
- `tests/tones/render.c` : niveau des notes (crête à −11 dBFS), ordre des trois notes, plus rien à entendre quand
  le poste les coupe, aux trois fréquences d'échantillonnage du DAB+.
- tous les bancs du dépôt, simulateur, construction de la radio.

**Pas encore essayé sur le poste.** À écouter en premier : la descente à l'extinction avec l'enceinte Bluetooth
reliée en mode « poste et enceinte » (le poste, retardé pour tomber avec elle, finit sa descente un peu après), et
les notes au retour d'un replay.
