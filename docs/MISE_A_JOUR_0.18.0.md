# Radio 0.18.0, module 0.17.0 : accorder le poste et l'enceinte avec le téléphone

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

### Un réglage par enceinte

Le retard et les volumes sont gardés pour chaque enceinte (huit au plus) et reviennent quand elle se relie. Le
retard d'une enceinte est à peu près fixe pendant une écoute ; il peut changer d'une connexion à l'autre ou
après une coupure. Si vous entendez un écho, refaites la mesure. Refaites-la aussi si vous changez le volume avec
les boutons de l'enceinte.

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

La mesure demande que le poste joue à 48 kHz (toute station DAB+ courante) ; sinon la page le dit.

## Essais

Sur ordinateur seulement :

- `tests/page` : le calcul, sur des enregistrements fabriqués et sur les vrais bips de la radio (écho, bruit, un
  côté muet, enceinte 20 dB plus faible), 35 essais ; `navigateur.js` : toute la mesure dans Chrome, en HTTPS,
  avec un faux micro : 263 ms attendus, 263 mesurés.
- `tests/pageqemu/lancer.sh` : le vrai serveur sur un ESP32 émulé, en HTTP et en HTTPS, avec et sans mémoire
  externe : 146 et 135 contrôles. Une connexion chiffrée se fait en 0,4 s environ dans l'émulateur.
- `tests/duo`, `tests/btduo` : bips, profils, sortie audio, liaison avec le téléphone et l'enceinte.
- Simulateur 4 sur 4 ; QR codes relus dans l'image de l'écran.

**Pas encore essayé sur le poste, ni avec un vrai téléphone.** À vérifier en premier : l'avertissement de Chrome
sur Android puis l'autorisation du micro, et la mesure dans une vraie pièce. Limite connue : un appareil qui
commence une connexion chiffrée puis se tait bloque la page une dizaine de secondes ; elle repart ensuite seule.
