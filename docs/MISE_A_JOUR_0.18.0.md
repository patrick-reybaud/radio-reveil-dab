# Radio 0.18.0, module 0.17.0 : accorder le poste et l'enceinte avec le téléphone, télécommande

27 décembre 2026. Les deux vont ensemble : installez la radio et le module.

## Ce qui change

### Poste et enceinte accordés par le micro du téléphone

Une enceinte Bluetooth joue avec un quart de seconde de retard environ, et rarement aussi fort que le poste.
Le téléphone écoute les deux et règle le poste.

1. Sur le poste : Bluetooth → « Poste et enceinte » → **Régler avec le téléphone**. Un QR code s'affiche.
2. Visez-le avec le téléphone, relié au même Wi-Fi que le poste. La page s'ouvre à la section « Enceinte ».
3. Touchez **Ouvrir la page sécurisée**. La première fois, le navigateur affiche un avertissement :
   « Paramètres avancés », puis « Continuer ».
4. Posez le téléphone là où vous écoutez, montez un peu le volume, touchez **Écouter et régler**, autorisez le
   micro et gardez le silence une vingtaine de secondes.

Le poste joue des bips, seul, puis avec l'enceinte. La page en tire l'écart de temps et l'écart de volume, et
envoie le réglage au poste : il attend l'enceinte, et le plus fort des deux est baissé. L'enregistrement reste
dans le téléphone et n'est pas gardé.

À la main : le retard (pas de 5 ms) et le volume de chaque côté se règlent sur l'écran du poste ou dans la page.

- Le poste doit être allumé : en veille, son ampli est coupé et la mesure est refusée, avec la raison.
- Si l'un des deux couvre l'autre, la page dit lequel n'a pas été entendu et ne règle rien. Rapprochez le
  téléphone de celui-là, ou changez le volume de l'enceinte avec ses boutons.
- **L'enceinte suit la même courbe de volume que le poste quand les deux jouent.** L'équilibre mesuré vaut ainsi
  à tous les volumes. À bas volume elle joue donc moins fort qu'en 0.17 : montez-la avec ses boutons, puis
  refaites la mesure. Quand elle joue seule, rien ne change.
- Un minuteur qui sonne s'entend maintenant dans le poste même quand l'enceinte joue seule, comme un réveil.

### Un réglage par enceinte

Le retard et les volumes sont gardés pour chaque enceinte (huit au plus) et reviennent quand elle se relie. Le
retard d'une enceinte est à peu près fixe pendant une écoute ; il peut changer d'une connexion à l'autre ou
après une coupure. Si vous entendez un écho, refaites la mesure. Refaites-la aussi si vous changez le volume avec
les boutons de l'enceinte.

### Télécommande : le poste piloté depuis sa page

La page du poste a une section **Télécommande**. Elle montre ce que montre l'écran pour l'essentiel : marche ou
veille, ce qui s'écoute (station DAB+, radio en ligne, replay, téléphone), son texte, le volume. Et elle agit :

- **Allumer**, **Mettre en veille** ;
- le volume, au curseur ou par − et + (des crans, comme la molette), dans la limite du volume maximal réglé
  sur le poste ;
- les huit **touches** (DAB+ ou radio en ligne), marquées quand elles jouent ;
- la **liste des stations DAB+**, avec un champ de recherche au-delà de douze, et **Précédente**, **Suivante** ;
- quand un réveil sonne : **Arrêter la sonnerie** et **Rappel**, rien d'autre, comme sur l'écran ; pour le
  minuteur, l'arrêt seul.

Un ordre de la page vaut un geste sur l'écran : il le rallume, et tout ce qui se fait depuis la page est écrit
au journal (sauf le volume). Comme le reste de la page, la télécommande est ouverte à qui est sur le réseau
de la maison, sans mot de passe.

En veille, le poste éteint d'habitude son module sans fil, donc sa page. Tant que la section Télécommande est
affichée, il le garde allumé, pour qu'on puisse le rallumer de là ; il le rendort vingt secondes après qu'on l'a
quittée. Avec le réglage « l'écran s'éteint », l'heure reste affichée pendant ce temps, et l'écran s'éteint
quand la page est quittée. Une page oubliée ouverte ne le tient pas éveillé toute la nuit : poste en veille,
au bout de dix minutes sans geste elle se met en pause, et le dit. Un appui long sur le bouton du poste
l'arrête toujours.

La page ne se sert qu'avec le Wi-Fi du poste allumé, comme le reste de la page (Réglages → Wi-Fi). Elle ne règle
ni les réveils ni l'égaliseur, et ne choisit pas un épisode du replay : cela reste sur l'écran.

### La page du poste en HTTPS

`https://<adresse du poste>:80/` ouvre la même page, chiffrée. Le micro du téléphone n'est donné qu'à une page
sécurisée. L'avertissement vient de ce que le poste fait lui-même son certificat : aucune autorité n'en délivre
pour une adresse de réseau domestique. Le certificat est gardé ; il est refait si l'adresse du poste change, et
l'avertissement revient alors une fois. La page ordinaire, en HTTP, marche comme avant.

### Déclarer un bug sans jeton

Réglages → Infos → Déclarer un bug affiche un QR code qui ouvre la page à la section « Bugs » : **Copier le
journal**, puis collez-le où vous voulez. Le ticket GitHub reste possible, avec son jeton.

### Téléphone relié pendant que l'enceinte joue

L'appairage d'un téléphone n'en finissait pas quand l'enceinte jouait. Le son vers l'enceinte se tait maintenant
pendant que le téléphone se relie (douze secondes au plus). C'est une hypothèse, pas une cause établie : le
journal dit ce qui se passe à chaque appel.

## Comment c'est fait

| Partie | Fichier |
|---|---|
| HTTP et HTTPS sur le même port : le premier octet dit lequel | `esp32/main/https.c` |
| Demandes de la page à la radio (`POST /synchro` ↔ messages `SYNC`) | `esp32/main/synchro.c` |
| Écoute et calcul, dans le téléphone | `esp32/main/page.html`, bloc « mesure » |
| Bips : glissements de 1 à 5 kHz pour le temps, bruit de 500 à 4000 Hz pour le volume, cycle de 4 s | `firmware/App/audio/bips.c` |
| Réponses de la radio, réglage appliqué | `firmware/App/bt/duoctl.c` |
| Réglage gardé par enceinte | `firmware/App/storage/spkprof.c` |
| Télécommande, côté radio : ordres exécutés, état redit à chaque changement (messages `TEL`) | `firmware/App/bt/telctl.c` |
| Télécommande, côté module : état gardé, rendu à la page (`GET /tel`), ordres (`POST /tel`) | `esp32/main/tele.c` |

La mesure demande que le poste joue à 48 kHz (toute station DAB+ courante) ; sinon la page le dit.

La télécommande n'interroge pas la radio à chaque lecture : la liaison entre la radio et le module brouille la
réception du DAB+ quand elle travaille sans pause. La radio dit son état au module quand il change ; le module
le garde et le rend à la page, qui le lit toutes les deux secondes. Vers la radio ne part qu'un mot toutes les
deux secondes (« la page regarde encore »), et l'état entier toutes les dix. Les touches et les stations ne sont
renvoyées que lorsqu'elles ont changé : la radio joint à son état une signature de sa liste. Une radio qui ne
répond pas (version d'avant) ne reçoit plus qu'une demande par minute : elle écrirait chacune dans son journal.

## Essais

Sur ordinateur seulement :

- `tests/page` : le calcul, sur des enregistrements fabriqués et sur les vrais bips de la radio (écho, bruit, un
  côté muet, pièces qui résonnent avec un côté 7 à 17 dB plus fort), 37 essais ; à part, 1 020 pièces simulées :
  776 mesures acceptées, aucune fausse, les autres refusées avec la raison ; `navigateur.js` : toute la mesure dans Chrome, en HTTPS,
  avec un faux micro : 263 ms attendus, 263 mesurés.
- `tests/pageqemu/lancer.sh` : le vrai serveur sur un ESP32 émulé, en HTTP et en HTTPS, avec et sans mémoire
  externe : 184 et 173 contrôles, télécommande comprise. Une connexion chiffrée se fait en 0,4 s environ dans l'émulateur.
- `tests/duo`, `tests/btduo` : bips, profils, sortie audio, liaison avec le téléphone et l'enceinte.
- `tests/tel` : la télécommande des deux côtés, face à une radio simulée (132 et 110 contrôles : messages
  perdus, radio muette, liste qui change en route, compteur de temps qui fait le tour) ; le JSON rendu à la
  page est relu par un vrai lecteur. `tests/page/telecommande.js` : la section dans Chrome, face au faux poste,
  55 contrôles (ordres, volume, liste relue, onglet caché, pause, pannes). `tests/veille` : le module gardé en
  veille tant que la page est ouverte.
- Simulateur 4 sur 4 ; QR codes relus dans l'image de l'écran.

**Pas encore essayé sur le poste, ni avec un vrai téléphone.** À vérifier en premier : l'avertissement de Chrome
sur Android puis l'autorisation du micro, et la mesure dans une vraie pièce. Limite connue : un appareil qui
commence une connexion chiffrée puis se tait bloque la page une dizaine de secondes ; elle repart ensuite seule.
