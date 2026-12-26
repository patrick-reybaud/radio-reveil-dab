#!/bin/sh
# Construit le banc, le fait tourner dans QEMU, et interroge son serveur avec curl.
#   . ~/esp/esp-idf/export.sh && ./lancer.sh            BUILD=<dossier> pour construire ailleurs
#   SANS_EXT=1 ./lancer.sh      le même essai sur un module sans mémoire externe (PSRAM absente)
set -e
cd "$(dirname "$0")"
B=${BUILD:-build}
Q=${QEMU:-qemu-system-xtensa}
PORT=${PORT:-8076}
SONS=../sons/sons
mkdir -p "$B"
J="$B/construction.log"
idf.py -B "$B" -D SDKCONFIG="$B/sdkconfig" build > "$J" 2>&1 || { grep -E "error|Error" "$J" | head; exit 1; }
(cd "$B" && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args > /dev/null)
C="$B/console.log"
: > "$C"
[ -n "$SANS_EXT" ] && EXT="" || EXT="-m 4M"
"$Q" -nographic -machine esp32 $EXT -drive file="$B/flash.bin",if=mtd,format=raw \
    -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:$PORT-:80 \
    -global driver=timer.esp32.timg,property=wdt_disable,value=true -serial file:"$C" -monitor none &
QPID=$!
trap 'kill $QPID 2>/dev/null' EXIT
for i in $(seq 1 60); do grep -q "^PRÊT" "$C" && break; sleep 1; done
grep -q "^PRÊT" "$C" || { echo "ÉCHEC : le banc n'a pas démarré"; tail -20 "$C"; exit 1; }

# Le module n'accepte que les demandes faites à son adresse : celle qu'il a dans QEMU
A="http://127.0.0.1:$PORT"
H="Host: 10.0.2.15"
T="X-Tuner: 1"
fails=0
# attendu <code> <morceau de la réponse> <ce qu'on vérifie> -- <arguments de curl>
attendu() {
    code=$1; mot=$2; quoi=$3; shift 4
    r=$(curl -s -m 180 -o "$B/reponse" -w '%{http_code}' -H "$H" "$@" || true)
    if [ "$r" = "$code" ] && { [ -z "$mot" ] || grep -q -- "$mot" "$B/reponse"; }; then
        echo "BON    $quoi"
    else
        echo "ÉCHEC  $quoi : code $r, réponse « $(head -c 200 "$B/reponse") »"
        fails=$((fails + 1))
    fi
}
head -c 1500 "$SONS/ton_440_44k_stereo.mp3" > "$B/petit.mp3"
head -c 9000 ../../LICENCES.md > "$B/texte.mp3"
python3 -c "
d = open('$SONS/ton_440_44k_stereo.mp3', 'rb').read()
open('$B/trois_megas.mp3', 'wb').write((d * 200)[:3 * 1024 * 1024])
open('$B/trop_gros.mp3', 'wb').write((d * 600)[:8 * 1024 * 1024 + 1])
open('$B/juste.mp3', 'wb').write((d * 600)[:8 * 1024 * 1024])"

attendu 200 "configuration</title>" "la page" -- "$A/"
attendu 200 '"maj":false' "l'état, hors mode mise à jour" -- "$A/status"
attendu 200 '{"ok":true,"places":8,"max":8388608,"sons":\[\]}' "liste vide" -- "$A/sons"
attendu 200 "« Réveil d'été » est dans le poste" "dépôt d'un MP3, nom avec accents" -- \
    -H "$T" --data-binary "@$SONS/ton_440_44k_stereo.mp3" "$A/son?nom=R%C3%A9veil_d%27%C3%A9t%C3%A9.mp3"
attendu 200 "{\"i\":0,\"octets\":16300,\"nom\":\"Réveil d'été\"}" "il est dans la liste" -- "$A/sons"
attendu 400 "porte déjà ce nom" "même nom refusé" -- \
    -H "$T" --data-binary "@$SONS/ton_330_22k_mono.mp3" "$A/son?nom=R%C3%A9veil%20d%27%C3%A9t%C3%A9.mp3"
attendu 400 "pas un MP3" "ce qui n'est pas un MP3 est refusé par la radio" -- \
    -H "$T" --data-binary "@$B/texte.mp3" "$A/son?nom=Texte.mp3"
attendu 400 "trop petit" "fichier trop petit" -- -H "$T" --data-binary "@$B/petit.mp3" "$A/son?nom=Petit.mp3"
attendu 400 "8 Mo au plus" "fichier trop grand : refusé, et la réponse arrive" -- \
    -H "$T" --data-binary "@$B/trop_gros.mp3" "$A/son?nom=Gros.mp3"
attendu 403 "refusée" "sans l'en-tête de la page : refusé" -- --data-binary "@$SONS/ton_330_22k_mono.mp3" "$A/son?nom=Sans.mp3"
H="Host: tuner.exemple.fr"
attendu 403 "refusée" "adresse demandée qui n'est pas celle du poste : refusé" -- \
    -H "$T" --data-binary "@$SONS/ton_330_22k_mono.mp3" "$A/son?nom=Ailleurs.mp3"
H="Host: 10.0.2.15:80"
attendu 200 "« Nocturne (live) » est dans le poste" "nom réduit aux caractères de la radio" -- \
    -H "$T" --data-binary "@$SONS/ton_550_48k_id3.mp3" "$A/son?nom=%E5%A4%9C%E6%9B%B2_Nocturne_%F0%9F%8E%B5_(live).mp3"
H="Host: 10.0.2.15"
attendu 200 "« Son » est dans le poste" "sans nom" -- -H "$T" --data-binary "@$SONS/ton_660_16k_mono.mp3" "$A/son"
attendu 200 "« Trois mégas » est dans le poste" "trois mégaoctets" -- \
    -H "$T" --data-binary "@$B/trois_megas.mp3" "$A/son?nom=Trois%20m%C3%A9gas.mp3"
attendu 200 "« Juste » est dans le poste" "la taille maximale, au dernier octet" -- \
    -H "$T" --data-binary "@$B/juste.mp3" "$A/son?nom=Juste.mp3"
attendu 200 '"nom":"Juste"' "la liste après ces dépôts" -- "$A/sons"
attendu 200 "Son supprimé" "suppression" -- -H "$T" -X POST "$A/son/suppr?i=0"
attendu 200 '"sons":\[{"i":1,' "le premier n'est plus dans la liste" -- "$A/sons"
attendu 500 "pas pu" "suppression d'un emplacement qui n'existe pas" -- -H "$T" -X POST "$A/son/suppr?i=99"
attendu 400 "Quel son" "suppression sans dire lequel" -- -H "$T" -X POST "$A/son/suppr"
attendu 403 "refusée" "suppression sans l'en-tête : refusée" -- -X POST "$A/son/suppr?i=1"
for n in 1 2 3 4; do
    attendu 200 "est dans le poste" "dépôt $n jusqu'au plein" -- -H "$T" --data-binary "@$SONS/ton_330_22k_mono.mp3" "$A/son?nom=Plein%20$n.mp3"
done
attendu 400 "emplacements du poste sont pris" "neuvième son refusé" -- \
    -H "$T" --data-binary "@$SONS/ton_330_22k_mono.mp3" "$A/son?nom=De%20trop.mp3"
attendu 200 "Clé Radio France enregistrée" "clé Radio France, sans clé de session" -- -H "$T" --data "abcd1234-ef56-7890" "$A/rpkey"
attendu 200 '"rf":"enregistrée"' "elle est notée" -- "$A/status"
attendu 400 "pas une clé" "clé mal formée" -- -H "$T" --data "pas une cle" "$A/rpkey"
attendu 403 "refusée" "clé sans l'en-tête : refusée" -- --data "abcd1234-ef56-7890" "$A/rpkey"
attendu 200 "effacée" "clé effacée" -- -H "$T" -X POST "$A/rpkey"
attendu 403 "Lancez d'abord la mise à jour sans fil" "micrologiciel de la radio, hors mode mise à jour : refusé" -- \
    -H "X-Update-Key: 1234567890" --data-binary "@$B/petit.mp3" "$A/radio"
attendu 403 "Lancez d'abord la mise à jour sans fil" "micrologiciel du module, hors mode mise à jour : refusé" -- \
    -H "X-Update-Key: 1234567890" --data-binary "@$B/petit.mp3" "$A/esp32"
attendu 200 "Tuner 1975" "la page répond encore" -- "$A/"

# ---- État et journal (radio 0.15.0)
# entete <nom> <valeur attendue> <ce qu'on vérifie> : dans les en-têtes de la dernière réponse
entete() {
    v=$(grep -i "^$1:" "$B/entetes" | tr -d '\r' | sed 's/^[^:]*: *//')
    if [ "$v" = "$2" ]; then echo "BON    $3"; else echo "ÉCHEC  $3 : $1 vaut « $v », attendu « $2 »"; fails=$((fails + 1)); fi
}
attendu 200 '"module":{"version":"0.14.0"' "état : le module" -- -H "$T" "$A/etat"
attendu 200 '"poste":{"version":"0.15.0","compile":"Dec 25 2026 12:00:00"' "état : le poste, dans l'ordre donné par la radio" -- -H "$T" "$A/etat"
attendu 200 '"enceinte":"Enceinte \\"du salon\\""' "état : guillemets protégés" -- -H "$T" "$A/etat"
attendu 200 '"traces":"812 lignes, 0 perdues"},"journal":{"premier":7,"dernier":9,"rempli":40000,"bloc":131056}}' "état : le journal" -- -H "$T" "$A/etat"
python3 -c "import json; json.load(open('$B/reponse'))" && echo "BON    état : JSON entier" || { echo "ÉCHEC  état : JSON illisible"; fails=$((fails + 1)); }
attendu 403 "refusée" "état sans l'en-tête de la page : refusé" -- "$A/etat"
attendu 200 "banc: bloc 9 ligne 00000" "journal : début du dernier bloc" -- -D "$B/entetes" -H "$T" "$A/journal?bloc=9&de=0"
entete X-Journal "9 16384 40000 131056 7 9" "journal : où lire la suite"
attendu 200 "banc: bloc 9 ligne 00624" "journal : fin du dernier bloc" -- -D "$B/entetes" -H "$T" "$A/journal?bloc=9&de=32768"
entete X-Journal "9 40000 40000 131056 7 9" "journal : à jour"
attendu 200 "" "journal : rien de plus quand on est à jour" -- -D "$B/entetes" -H "$T" "$A/journal?bloc=9&de=40000"
entete X-Journal "9 40000 40000 131056 7 9" "journal : position inchangée"
[ ! -s "$B/reponse" ] && echo "BON    journal : corps vide" || { echo "ÉCHEC  journal : corps non vide"; fails=$((fails + 1)); }
attendu 404 "n'existe pas" "journal : bloc trop ancien" -- -D "$B/entetes" -H "$T" "$A/journal?bloc=3&de=0"
entete X-Journal "0 0 0 131056 7 9" "journal : blocs présents rendus avec le refus"
attendu 400 "Quel bloc" "journal : sans numéro de bloc" -- -H "$T" "$A/journal"
attendu 403 "refusée" "journal sans l'en-tête de la page : refusé" -- "$A/journal?bloc=9&de=0"
# Un bloc entier, morceau par morceau comme le fait la page, comparé à ce que la radio simulée contient
: > "$B/bloc7"
de=0
while [ "$de" -lt 131056 ]; do
    curl -s -m 60 -H "$H" -H "$T" -D "$B/entetes" -o "$B/morceau" "$A/journal?bloc=7&de=$de" || break
    cat "$B/morceau" >> "$B/bloc7"
    suite=$(grep -i "^X-Journal:" "$B/entetes" | tr -d '\r' | awk '{print $3}')
    [ "${suite:-0}" -gt "$de" ] || break
    de=$suite
done
python3 - "$B/bloc7" <<'PY' && echo "BON    journal : un bloc de 128 Ko lu en entier, octets de flash effacée retirés" || { echo "ÉCHEC  journal : bloc lu différent de celui de la radio"; fails=$((fails + 1)); }
import sys
def ligne(seq, n):
    t = "2026-12-25 14:00:00.000 %s %s banc: bloc %d ligne %05d " % ("R" if n % 3 else "M", "IWE"[n % 7 % 3], seq, n)
    return (t + "." * (63 - len(t)) + "\n").encode()
brut = bytearray(b"".join(ligne(7, n) for n in range(131056 // 64 + 1))[:131056])
attendu = bytes(b for p, b in enumerate(brut) if p % 4096 not in (100, 101))
lu = open(sys.argv[1], "rb").read()
sys.exit(0 if lu == attendu else 1)
PY
attendu 200 "banc: banc de la page de configuration" "traces du module, en direct" -- -D "$B/entetes" -H "$T" "$A/journal/module"
grep -qi "^X-Horloge: [0-9]" "$B/entetes" && echo "BON    traces du module : horloge rendue" || { echo "ÉCHEC  traces du module : pas d'horloge"; fails=$((fails + 1)); }
attendu 200 "démarrage du module 0.14.0" "traces du module : la cause du démarrage" -- -H "$T" "$A/journal/module"
attendu 403 "refusée" "traces du module sans l'en-tête : refusées" -- "$A/journal/module"
# Radio qui ne répond pas (éteinte, ou d'avant la 0.15.0)
attendu 200 "enregistrée" "(la radio se tait)" -- -H "$T" --data "radio-muette-1" "$A/rpkey"
attendu 200 '"poste":null,"journal":null}' "radio muette : état sans poste ni journal" -- -H "$T" "$A/etat"
attendu 503 "ne répond pas" "radio muette : journal refusé, avec la raison" -- -H "$T" "$A/journal?bloc=9&de=0"
attendu 200 "banc: " "radio muette : les traces du module restent lisibles" -- -H "$T" "$A/journal/module"
attendu 200 "enregistrée" "(la radio revient)" -- -H "$T" --data "radio-revient-1" "$A/rpkey"
attendu 200 '"poste":{"version":"0.15.0"' "radio revenue : état complet" -- -H "$T" "$A/etat"
attendu 200 "effacée" "(clé effacée)" -- -H "$T" -X POST "$A/rpkey"

sleep 2
bilan=$(grep "^bilan" "$C" | tail -1)
echo "$bilan"
echo "$bilan" | grep -q "^bilan : 0 anomalie" || fails=$((fails + 1))
marge=$(echo "$bilan" | sed 's/.*serveur \([0-9]*\) octets.*/\1/')
[ "${marge:-0}" -ge 1500 ] || { echo "ÉCHEC  pile du serveur : $marge octets de marge seulement"; fails=$((fails + 1)); }
grep -q "Guru Meditation\|abort()\|Backtrace" "$C" && { echo "ÉCHEC  le module s'est arrêté"; fails=$((fails + 1)); }

# ---- Arrêt sur erreur, provoqué : au démarrage suivant, les traces disent où et pourquoi
curl -s -m 10 -H "$H" -H "$T" --data "plantage-du-banc" "$A/rpkey" > /dev/null 2>&1 || true
for i in $(seq 1 60); do [ "$(grep -c "^PRÊT" "$C")" -ge 2 ] && break; sleep 1; done
if [ "$(grep -c "^PRÊT" "$C")" -ge 2 ]; then
    echo "BON    le module a redémarré après l'arrêt"
    attendu 200 "le module s'était arrêté : arrêt sur erreur" "après l'arrêt : il est signalé" -- -H "$T" "$A/journal/module"
    attendu 200 "cause : StoreProhibited, tâche httpd" "après l'arrêt : la cause et la tâche" -- -H "$T" "$A/journal/module"
    attendu 200 "pile d'appels : 0x40" "après l'arrêt : la pile d'appels" -- -H "$T" "$A/journal/module"
    attendu 200 "banc: plantage demandé par l'essai" "après l'arrêt : les traces d'avant sont encore là" -- -H "$T" "$A/journal/module"
    attendu 200 "datent d'avant son redémarrage" "après l'arrêt : et elles sont marquées" -- -H "$T" "$A/journal/module"
    grep "pile d'appels" "$B/reponse" | head -1
    attendu 200 '"reset":"arrêt sur erreur"' "après l'arrêt : l'état le dit aussi" -- -H "$T" "$A/etat"
else
    echo "ÉCHEC  le module n'a pas redémarré après l'arrêt provoqué"; tail -15 "$C"
    fails=$((fails + 1))
fi
echo "page de configuration : $fails échec(s)"
[ "$fails" = 0 ]
