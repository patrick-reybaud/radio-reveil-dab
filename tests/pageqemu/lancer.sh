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
# Faux GitHub, pour la déclaration d'un bug : il garde chaque requête reçue dans $B/github
GH="$B/github"
rm -rf "$GH"
python3 faux_github.py 8077 "$GH" > "$B/github.log" 2>&1 &
GPID=$!
[ -n "$SANS_EXT" ] && EXT="" || EXT="-m 4M"
"$Q" -nographic -machine esp32 $EXT -drive file="$B/flash.bin",if=mtd,format=raw \
    -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:$PORT-:80 \
    -global driver=timer.esp32.timg,property=wdt_disable,value=true -serial file:"$C" -monitor none &
QPID=$!
trap 'kill $QPID $GPID 2>/dev/null' EXIT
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
attendu 200 "wifi:morceaux recollés" "traces du module : une ligne écrite en trois fois n'en fait qu'une" -- -H "$T" "$A/journal/module"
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

# ---- HTTPS, sur le même port (https.c) : certificat fait par le module, à son adresse
S="https://127.0.0.1:$PORT"
empreinte() { echo | openssl s_client -connect 127.0.0.1:$PORT 2>/dev/null | openssl x509 -noout -fingerprint -sha256 2>/dev/null; }
if [ -n "$SANS_EXT" ]; then
    curl -sk -m 20 -o /dev/null -H "$H" "$S/" && { echo "ÉCHEC  sans mémoire externe : le HTTPS devrait être absent"; fails=$((fails + 1)); } \
        || echo "BON    sans mémoire externe : pas de HTTPS"
    attendu 200 "configuration</title>" "et la page en clair répond toujours" -- "$A/"
else
    echo | openssl s_client -connect 127.0.0.1:$PORT 2>/dev/null | openssl x509 -noout -text > "$B/certificat.txt" 2>/dev/null || true
    grep -q "IP Address:10.0.2.15" "$B/certificat.txt" && grep -q "TLS Web Server Authentication" "$B/certificat.txt" \
        && grep -q "CN *= *Tuner 1975" "$B/certificat.txt" && echo "BON    HTTPS : certificat à l'adresse du poste" \
        || { echo "ÉCHEC  HTTPS : certificat inattendu"; cat "$B/certificat.txt" | head -20; fails=$((fails + 1)); }
    EMP=$(empreinte)
    curl -s -m 20 -o /dev/null -H "$H" "$S/" && { echo "ÉCHEC  HTTPS : certificat accepté sans rien demander ?"; fails=$((fails + 1)); } \
        || echo "BON    HTTPS : refusé par qui exige une autorité (l'avertissement du navigateur)"
    attendu 200 "configuration</title>" "HTTPS : la page" -- -k "$S/"
    cmp -s "$B/reponse" ../../esp32/main/page.html && echo "BON    HTTPS : la page est entière" || { echo "ÉCHEC  HTTPS : page différente du fichier"; fails=$((fails + 1)); }
    attendu 200 '"module":{"version":"0.14.0"' "HTTPS : l'état" -- -k -H "$T" "$S/etat"
    attendu 403 "refusée" "HTTPS : sans l'en-tête de la page, refusé aussi" -- -k "$S/etat"
    attendu 200 "banc: bloc 9 ligne 00000" "HTTPS : le journal" -- -k -H "$T" "$S/journal?bloc=9&de=0"
    attendu 200 "Son supprimé" "(HTTPS : une place libre)" -- -k -H "$T" -X POST "$S/son/suppr?i=1"
    attendu 200 "« Chiffré » est dans le poste" "HTTPS : dépôt de trois mégaoctets" -- -k -H "$T" --data-binary "@$B/trois_megas.mp3" "$S/son?nom=Chiffr%C3%A9.mp3"
    # plusieurs demandes sur la même connexion, puis des connexions ouvertes d'avance et muettes
    curl -sk -m 60 -H "$H" -H "$T" -w '%{num_connects} ' -o /dev/null "$S/status" -o /dev/null "$S/etat" -o /dev/null "$S/sons" > "$B/connexions"
    [ "$(tr -d ' ' < "$B/connexions")" = 100 ] && echo "BON    HTTPS : trois demandes sur une seule connexion" || { echo "ÉCHEC  HTTPS : connexions $(cat "$B/connexions")"; fails=$((fails + 1)); }
    python3 - "$PORT" <<'PY' && echo "BON    connexions muettes, ou fermées au milieu de l'échange : la page répond toujours" || { echo "ÉCHEC  une connexion muette ou coupée arrête le serveur"; fails=$((fails + 1)); }
import socket, ssl, sys, time, urllib.request
port = int(sys.argv[1])
muettes = [socket.create_connection(("127.0.0.1", port)) for _ in range(4)]
def page(schema):
    c = ssl._create_unverified_context() if schema == "https" else None
    q = urllib.request.Request("%s://127.0.0.1:%d/status" % (schema, port), headers={"Host": "10.0.2.15"})
    t = time.time(); r = urllib.request.urlopen(q, timeout=25, context=c).read(); return time.time() - t
page("http"); page("https")
for debut in (b"\x16", b"\x16\x03\x01\x02\x00\x01", b"\x16\x03\x01\x00\x05abcde", b"\x16" * 700):
    s = socket.create_connection(("127.0.0.1", port)); s.sendall(debut); s.close()
s = socket.create_connection(("127.0.0.1", port)); s.sendall(b"\x16\x03\x01")     # commence et se tait
d = page("http")
print("   derrière un échange commencé et muet : %.1f s" % d)
# échange mené jusqu'au bout, puis rien : la connexion que Chrome ouvre d'avance
c = ssl._create_unverified_context()
avance = c.wrap_socket(socket.create_connection(("127.0.0.1", port)))
time.sleep(1)
e = page("http")
print("   derrière une connexion chiffrée ouverte d'avance et muette : %.1f s" % e)
avance.settimeout(5)
try:
    reste = avance.recv(100)
except OSError as x:
    reste = b""
print("   ce que reçoit cette connexion : %r" % reste[:40])
for _ in range(12):
    page("https")
sys.exit(0 if d < 12 and e < 3 and not reste else 1)
PY
    [ "$(empreinte)" = "$EMP" ] && [ -n "$EMP" ] && echo "BON    HTTPS : toujours le même certificat" || { echo "ÉCHEC  HTTPS : le certificat a changé"; fails=$((fails + 1)); }
    grep "https: connexion chiffrée" "$C" | tail -1
fi

# ---- Poste et enceinte (synchro.c), réglés par la page
[ -n "$SANS_EXT" ] && { X="$A"; K=""; } || { X="$S"; K="-k"; }
sync() { attendu "$1" "$2" "$3" -- $K -H "$T" --data "$4" "$X/synchro"; }
sync 200 '{"phase":1,"mode":0,"retard":350,"poste":0,"enceinte":0,"mesure":false,"propre":127,"np":0,"ne":0}' "enceinte : l'état de la radio" "ETAT"
sync 200 '"phase":2' "enceinte : bips lancés, et pas confondus avec un état qui arrivait" "BIPS 5"
sync 200 '"np":-200,"ne":-100' "enceinte : bips de mesure, chaque côté à son niveau" "BIPS 6 -200 -100"
sync 200 '"phase":1' "enceinte : bips arrêtés" "BIPS 0"
sync 200 '"phase":2' "enceinte : bips d'essai à l'oreille" "ESSAI 30"
sync 200 '"phase":1' "enceinte : bips d'essai arrêtés" "BIPS 0"
sync 200 '"np":1,"ne":1' "enceinte : radio d'avant la 0.18.2, qui ne dit pas ses niveaux" "BIPS 27"
sync 200 '"phase":1' "enceinte : ces bips arrêtés" "BIPS 0"
sync 200 '"retard":265,"poste":0,"enceinte":-10,"mesure":true' "enceinte : réglage mesuré" "REGLE 263 0 -10 1"
sync 200 '"retard":270,"poste":-250,"enceinte":0,"mesure":false' "enceinte : réglage à la main" "REGLE 270 -250 0 0"
sync 200 '"mode":3' "enceinte : mode" "MODE 3"
sync 200 "Noté" "enceinte : bilan d'une mesure" "BILAN bon retard=263.4 ecart=-4 cycles=6"
sleep 1
grep -q "synchro: mesure au micro : bon retard=263.4 ecart=-4 cycles=6" "$C" && echo "BON    enceinte : ce bilan est au journal" || { echo "ÉCHEC  enceinte : bilan absent du journal"; fails=$((fails + 1)); }
sync 409 "en veille" "enceinte : poste en veille, refusé avec la raison" "BIPS 28"
sync 409 "pas à 48 kHz" "enceinte : refus de la radio, avec sa cause" "BIPS 29"
sync 200 '"mode":3' "enceinte : un refus ne gêne pas la demande suivante" "ETAT"
for d in "" "BIPS" "BIPS 31" "BIPS -1" "BIPS 5 5" "MODE 4" "REGLE 100 0 0" "REGLE 1001 0 0 1" "REGLE 100 5 0 1" "REGLE 100 0 -251 1" "BIPS 5 1 0" "BIPS 5 0 -901" "BIPS 5 -1 -1 -1" "BIPS 0 -10 -10" "ESSAI" "ESSAI 31" "ESSAI 2 -10 -10" "REGLE 100 0 0 2" \
    "HELLO" "BIPS 5; UPDATE OFF" "BILAN" "ETAT et une demande bien trop longue" "BILAN $(printf '%0200d' 0)"; do
    sync 400 "incomprise" "enceinte : « $d » refusé" "$d"
done
attendu 403 "refusée" "enceinte : sans l'en-tête de la page, refusé" -- $K --data "ETAT" "$X/synchro"
# ---- Dernière écoute des micros du module (micro.c), à télécharger par la page
attendu 403 "refusée" "écoute du poste : sans l'en-tête de la page, refusée" -- $K "$X/micro.wav"
attendu 404 "Pas d'écoute" "écoute du poste : aucune encore, dit en clair" -- $K -H "$T" "$X/micro.wav"
attendu 200 "RIFF" "écoute du poste : le fichier est donné" -- $K -H "$T" "$X/micro.wav"
python3 - "$B/reponse" <<'PY' && echo "BON    écoute du poste : 3000 octets, chacun à sa place" || { echo "ÉCHEC  écoute du poste : contenu du fichier"; fails=$((fails + 1)); }
import sys
d = open(sys.argv[1], 'rb').read()
sys.exit(0 if len(d) == 3000 and d[:4] == b'RIFF' and all(d[i] == (i * 7) & 255 for i in range(4, 3000)) else 1)
PY
curl -s -m 20 -H "$H" -H "$T" --data "enceinte-absente" "$A/rpkey" > /dev/null
sync 409 "Aucune enceinte" "enceinte détachée : pas de bips" "BIPS 5"
sync 200 '"phase":0' "enceinte détachée : l'état le dit" "ETAT"
sleep 3      # les états que la radio envoie d'elle-même sont arrivés : après, elle se tait vraiment
curl -s -m 20 -H "$H" -H "$T" --data "radio-muette-1" "$A/rpkey" > /dev/null
sync 409 "il faut la version 0.18.2" "radio d'avant : la page dit ce qu'il faut" "ETAT"
curl -s -m 20 -H "$H" -H "$T" --data "radio-revient-1" "$A/rpkey" > /dev/null
curl -s -m 20 -H "$H" -H "$T" -X POST "$A/rpkey" > /dev/null

# ---- Déclaration d'un bug (module 0.15.0) : le vrai envoi (bug.c, bugcat.c) vers le faux GitHub. La
# radio simulée déclare le bug quand elle reçoit la clé « bug-du-banc ».
# evenement <motif> <n> <ce qu'on vérifie> : la console doit montrer <motif> une n-ième fois, en une minute au plus
evenement() {
    for i in $(seq 1 60); do
        [ "$(grep -c -- "$1" "$C")" -ge "$2" ] && { echo "BON    $3"; return 0; }
        sleep 1
    done
    echo "ÉCHEC  $3 : « $1 » attendu $2 fois dans la console, vu $(grep -c -- "$1" "$C")"; grep "BUG" "$C" | tail -4
    fails=$((fails + 1))
}
# jeton <jeton> <état attendu dans /status> <ce qu'on vérifie>
jeton() {
    attendu 200 "enregistré" "jeton « $1 » déposé" -- -H "$T" --data "$1" "$A/ghjeton"
    for i in $(seq 1 30); do
        curl -s -m 10 -H "$H" "$A/status" | grep -q "\"gh\":\"$2\"" && { echo "BON    $3"; return 0; }
        sleep 1
    done
    echo "ÉCHEC  $3 : $(curl -s -m 10 -H "$H" "$A/status" | sed 's/.*"gh":"\([^"]*\)".*/\1/')"; fails=$((fails + 1))
}
declarer() { curl -s -m 20 -H "$H" -H "$T" --data "bug-du-banc" "$A/rpkey" > /dev/null; }
[ -n "$SANS_EXT" ] && MESSAGES=1 || MESSAGES=4
attendu 200 '"gh":"absent","depot":"patrick-reybaud/radio-reveil-dab","ticket":0' "bug : ni jeton ni ticket au départ" -- "$A/status"
attendu 403 "refusée" "jeton sans l'en-tête de la page : refusé" -- --data "github_pat_bon_0123456789abcdef" "$A/ghjeton"
attendu 400 "pas un jeton" "jeton mal formé" -- -H "$T" --data "trop court" "$A/ghjeton"
attendu 400 "pas un jeton" "jeton avec un signe interdit" -- -H "$T" --data "github_pat_bon-0123456789abcdef" "$A/ghjeton"
declarer
evenement "radio ← BUG ERR JETON" 1 "bug sans jeton : refusé, avec la cause"
jeton "github_pat_bon_0123456789abcdefghijABCDEFGHIJ" "enregistré, accepté par GitHub" "jeton bon : GitHub l'accepte, sans qu'un ticket soit créé"
[ "$(ls "$GH"/*.json 2>/dev/null | wc -l | tr -d ' ')" = 1 ] && [ "$(cat "$GH/001.json")" = "{}" ] && echo "BON    vérification du jeton : un ticket sans titre, que GitHub refuse" || { echo "ÉCHEC  vérification du jeton : requête inattendue"; fails=$((fails + 1)); }
grep -q "github_pat_[a-z]*_0123" "$C" && { echo "ÉCHEC  le jeton est écrit dans les traces"; fails=$((fails + 1)); } || echo "BON    le jeton n'est pas écrit dans les traces"
declarer
evenement "radio ← BUG DONE 1 $MESSAGES" 1 "bug déclaré : ticket n° 1, $MESSAGES message(s)"
python3 - "$GH" "$MESSAGES" <<'PY' && echo "BON    ticket relu : titre, étiquettes, état, jeton en en-tête, journal entier et dans l'ordre" || { echo "ÉCHEC  ticket reçu par GitHub différent de l'attendu"; fails=$((fails + 1)); }
import json, re, sys, glob, os
d, messages = sys.argv[1], int(sys.argv[2])
def req(n):
    return json.load(open(os.path.join(d, "%03d.meta" % n))), json.load(open(os.path.join(d, "%03d.json" % n), encoding="utf-8"))
def ligne(seq, n):
    t = "2026-12-25 14:00:00.000 %s %s banc: bloc %d ligne %05d " % ("R" if n % 3 else "M", "IWE"[n % 7 % 3], seq, n)
    return (t + "." * (63 - len(t)) + "\n").encode()
def bloc(seq, taille):
    b = bytearray(b"".join(ligne(seq, n) for n in range(taille // 64 + 1))[:taille])
    return bytes(x if p % 4096 not in (100, 101) else 0xFF for p, x in enumerate(b))
brut = bloc(7, 131056) + bloc(8, 131056) + bloc(9, 40000)
ok = True
def controle(vrai, quoi):
    global ok
    if not vrai:
        ok = False
        print("   " + quoi)
m, t = req(2)                    # 001 : la vérification du jeton
controle(m["chemin"] == "/repos/essai/poste/issues" and m["code"] == 201, "ticket : chemin ou réponse (%s, %s)" % (m["chemin"], m["code"]))
e = {k.lower(): v for k, v in m["entetes"].items()}
controle(e.get("authorization") == "Bearer github_pat_bon_0123456789abcdefghijABCDEFGHIJ", "ticket : jeton en en-tête")
controle(e.get("accept") == "application/vnd.github+json" and e.get("user-agent") == "radio-reveil" and e.get("content-type") == "application/json"
         and e.get("x-github-api-version") == "2022-11-28", "ticket : en-têtes (%s)" % e)
controle(t["title"] == 'Le réveil n\'a pas sonné : écran noir, « essai » et \\ "guillemets" (2)', "ticket : titre (%r)" % t["title"])
controle(t["labels"] == ["bug", "poste"], "ticket : étiquettes")
c = t["body"]
controle(c.startswith("<!-- bug déclaré depuis le poste -->\n"), "ticket : marque en tête")
for mot in ("- Radio : 0.15.0\n", "- Écoute : FRANCE INTER\n", "- Téléphone : aucun\n", "- Enceinte : reliée\n", "- Dernier démarrage : ",
            "- Bluetooth : allumé\n"):
    controle(mot in c, "ticket : « %s » manque" % mot.strip())
controle(re.search(r"### Module\n- Version : \d+\.\d+\.\d+\n", c), "ticket : version du module")
controle('du salon' not in c, "ticket : le nom de l'enceinte y est")
journaux = []
for n in range(2, 2 + messages):
    m, x = req(n)
    controle(m["code"] == 201 and len(x["body"].encode()) <= 65536, "message %d : code %s, %d octets" % (n - 1, m["code"], len(x["body"].encode())))
    if n > 2:
        controle(m["chemin"] == "/repos/essai/poste/issues/1/comments", "commentaire : chemin %s" % m["chemin"])
        controle(x["body"].startswith("**Journal du poste, suite %d sur %d**" % (n - 2, messages - 1)), "commentaire %d : en-tête" % (n - 2))
    journaux.append(re.findall(r"```text\n(.*?)```\n", x["body"], re.S)[0])
lu = "".join(reversed(journaux))
# ce que le module devait prendre : les 56 derniers Ko puis 60 Ko par commentaire, ou 8 Ko sans mémoire externe
tailles = [56000, 60000, 60000, 60000] if messages == 4 else [8000]
debut = len(brut) - sum(tailles)
premier = brut.index(b"\n", debut - 2) + 1
voulu = "".join(l.rstrip(" ") + "\n" for l in brut[premier:].replace(b"\xff", b"").decode().split("\n") if l)
if lu != voulu:
    a, b = lu.split("\n"), voulu.split("\n")
    i = next((i for i, (p, q) in enumerate(zip(a, b)) if p != q), min(len(a), len(b)))
    controle(False, "journal : %d lignes lues, %d attendues ; première différence ligne %d : %r / %r" % (len(a), len(b), i, a[i:i + 1], b[i:i + 1]))
controle(not glob.glob(os.path.join(d, "%03d.json" % (2 + messages))), "une requête de trop")
sys.exit(0 if ok else 1)
PY
attendu 200 '"ticket":1' "le numéro du ticket est gardé pour la page" -- "$A/status"
# Le même titre redemandé aussitôt (la radio n'a pas reçu l'issue) : le même ticket, pas un second
curl -s -m 20 -H "$H" -H "$T" --data "bug-encore-1" "$A/rpkey" > /dev/null
evenement "radio ← BUG DONE 1 $MESSAGES" 2 "même titre redemandé : le numéro déjà donné est rendu"
[ "$(ls "$GH"/*.json | wc -l | tr -d ' ')" = $((1 + MESSAGES)) ] && echo "BON    même titre redemandé : GitHub n'a rien reçu de plus" || { echo "ÉCHEC  même titre redemandé : un second ticket est parti"; fails=$((fails + 1)); }
grep -q "radio ← BUG DONE 1 $MESSAGES [0-9a-f]\{4\}" "$C" && echo "BON    l'issue porte le CRC du titre" || { echo "ÉCHEC  l'issue ne porte pas le CRC du titre"; fails=$((fails + 1)); }
# Radio sans journal (mémoire externe muette) : le ticket part avec les traces du module
curl -s -m 20 -H "$H" -H "$T" --data "journal-absent-1" "$A/rpkey" > /dev/null
declarer
evenement "radio ← BUG DONE 2 1" 1 "radio sans journal : ticket n° 2, un seul message"
N=$(ls "$GH"/*.json | wc -l | tr -d ' ')
python3 -c "
import json,sys
b=json.load(open(sys.argv[1],encoding='utf-8'))['body']
sys.exit(0 if 'pas rendu son journal (sa mémoire externe ne répond pas)' in b and 'banc: banc de la page de configuration' in b and 'bug: ticket n° 1 créé' in b else 1)" "$GH/$(printf %03d "$N").json" \
    && echo "BON    radio sans journal : dit dans le ticket, avec les traces du module" || { echo "ÉCHEC  radio sans journal : ticket inattendu"; fails=$((fails + 1)); }
curl -s -m 20 -H "$H" -H "$T" --data "journal-revient-1" "$A/rpkey" > /dev/null
# Ce que GitHub peut répondre de travers
jeton "github_pat_refus_0123456789abcdef" "enregistré, mais refusé par GitHub" "jeton faux : GitHub le refuse, la page le dit"
declarer
evenement "radio ← BUG ERR REFUS" 1 "bug avec un jeton refusé : la cause va à la radio"
jeton "github_pat_droit_0123456789abcdef" "enregistré, mais sans le droit de créer un ticket" "jeton sans la permission : la page le dit"
declarer
evenement "radio ← BUG ERR DROIT" 1 "bug avec un jeton sans permission : la cause va à la radio"
jeton "github_pat_erreur_0123456789abcdef" "enregistré, non vérifié (GitHub injoignable)" "GitHub en panne : jeton non vérifié"
declarer
evenement "radio ← BUG ERR GITHUB 500" 1 "GitHub en panne : la réponse va à la radio"
jeton "github_pat_limite_0123456789abcdef" "enregistré, mais sans le droit de créer un ticket" "(jeton pour l'essai suivant)"
declarer
evenement "radio ← BUG ERR GITHUB 403" 1 "trop de demandes à GitHub : ce n'est pas le jeton qui est mis en cause"
kill $GPID 2>/dev/null; sleep 1
jeton "github_pat_bon_0123456789abcdefghijABCDEFGHIJ" "enregistré, non vérifié (GitHub injoignable)" "GitHub injoignable : jeton non vérifié"
declarer
evenement "radio ← BUG ERR NET" 1 "GitHub injoignable : la cause va à la radio"
attendu 200 "Jeton GitHub effacé" "jeton effacé" -- -H "$T" -X POST "$A/ghjeton"
attendu 200 '"gh":"absent"' "il n'y est plus" -- "$A/status"
attendu 200 "effacée" "(clé effacée)" -- -H "$T" -X POST "$A/rpkey"
marge=$(grep "^tâche maj" "$C" | tail -1 | sed 's/[^0-9]*\([0-9]*\).*/\1/')
[ "${marge:-0}" -ge 1500 ] && echo "BON    pile de la tâche qui parle à GitHub : $marge octets de marge" || { echo "ÉCHEC  pile de la tâche qui parle à GitHub : ${marge:-?} octets de marge"; fails=$((fails + 1)); }

# ---- Télécommande (tele.c) : l'état que la radio pousse, lu sans l'interroger ; les ordres de la page.
# (Après les tickets : chaque connexion chiffrée écrit une ligne dans les traces du module, et l'essai du
# ticket « radio sans journal » doit y retrouver la première ligne du démarrage.)
tel() { attendu "$1" "$2" "$3" -- $K -H "$T" --data "$4" "$X/tel"; }
lire() { attendu 200 "$1" "$2" -- $K -H "$T" "$X/tel$3"; }
lire '{"etat":false}' "télécommande : rien tant que la radio n'a rien dit"
sleep 1
lire '{"etat":true,"age":[0-9]*,"mode":1,"vol":30,"max":90,"n":5,"sig":"B00B","sid":"F201","src":"D","nom":"FRANCE INTER","texte":"Le 7/9.30 avec les invités de la matinale"}' \
    "télécommande : l'état, à la lecture suivante"
n0=$(grep -c "radio ← TEL" "$C")
for i in 1 2 3 4 5 6 7 8 9 10; do curl -s -m 20 $K -H "$H" -H "$T" "$X/tel" > /dev/null; done
n1=$(grep -c "radio ← TEL" "$C")
[ $((n1 - n0)) -le 2 ] && echo "BON    télécommande : dix lectures de suite, $((n1 - n0)) message(s) vers la radio" || { echo "ÉCHEC  télécommande : dix lectures, $((n1 - n0)) messages vers la radio"; fails=$((fails + 1)); }
tel 200 "" "télécommande : volume" "VOL 55"
sleep 1
lire '"vol":55' "télécommande : le volume a suivi"
tel 200 "" "télécommande : volume au-delà du maximum du poste" "VOL 100"
tel 200 "" "télécommande : un cran de moins" "VOL-"
tel 200 "" "télécommande : un cran de plus" "VOL+"
tel 200 "" "télécommande : station suivante" "NEXT"
sleep 1
lire '"vol":90,"max":90,"n":5,"sig":"B00B","sid":"F203","src":"D","nom":"FRANCE MUSIQUE"' "télécommande : borné à 90, FRANCE MUSIQUE"
tel 200 "" "télécommande : une station par son numéro" "SID 1234"
sleep 1
lire '"sid":"1234","src":"D","nom":"Radio \\"Guillemets\\" & <b>"' "télécommande : un nom avec guillemets, en JSON correct"
tel 200 "" "télécommande : veille" "OFF"
sleep 1
lire '"mode":0,"vol":90,"max":90,"n":5,"sig":"B00B","sid":"0","src":"-","nom":"","texte":""}' "télécommande : en veille, plus rien à l'écoute"
tel 200 "" "télécommande : marche" "ON"
lire "" "télécommande : la liste est demandée à la radio" "?l=1"
sleep 2
lire '"presets":\[{"k":"D","nom":"FRANCE INTER"},{"k":"-","nom":""},{"k":"-","nom":""},{"k":"W","nom":"Radio Meuh"}' "télécommande : les touches" "?l=1"
curl -s -m 20 $K -H "$H" -H "$T" "$X/tel?l=1" > "$B/tel.json"
python3 - "$B/tel.json" $SANS_EXT <<'PY' && echo "BON    télécommande : état et liste relus par un vrai lecteur JSON" || { echo "ÉCHEC  télécommande : JSON de la liste"; fails=$((fails + 1)); }
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
assert d["etat"] and d["mode"] == 1 and len(d["presets"]) == 8
if len(sys.argv) > 2:       # module sans mémoire externe : les touches, pas de liste de stations
    assert d["stations"] == [], d["stations"]
else:
    assert [s["sid"] for s in d["stations"]] == ["F224", "F202", "F201", "F203", "1234"], d["stations"]
    assert d["stations"][4]["nom"] == 'Radio "Guillemets" & <b>' and d["stations"][1]["nom"] == "FRANCE CULTURE"
PY
n0=$(grep -c "radio ← TEL LIST" "$C")
for i in 1 2 3; do curl -s -m 20 $K -H "$H" -H "$T" "$X/tel?l=1" > /dev/null; done
[ "$(grep -c "radio ← TEL LIST" "$C")" = "$n0" ] && [ "$n0" = 1 ] && echo "BON    télécommande : la liste n'est demandée qu'une fois à la radio" || { echo "ÉCHEC  télécommande : liste demandée $(grep -c "radio ← TEL LIST" "$C") fois"; fails=$((fails + 1)); }
for d in "" "VOL" "VOL 101" "VOL -1" "VOL +" "VOL++" "P 0" "P 9" "SID 0" "LIST" "?" "W" "BT OFF" "ON; OFF" "UPDATE ON 1234" "un ordre bien trop long pour le tampon"; do
    tel 400 "incompris" "télécommande : « $d » refusé" "$d"
done
attendu 403 "refusée" "télécommande : ordre sans l'en-tête de la page, refusé" -- $K --data "OFF" "$X/tel"
attendu 403 "refusée" "télécommande : lecture sans l'en-tête de la page, refusée" -- $K "$X/tel"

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
    [ -n "$SANS_EXT" ] || { [ "$(empreinte)" = "$EMP" ] && echo "BON    après l'arrêt : le même certificat, relu des réglages" \
        || { echo "ÉCHEC  après l'arrêt : le certificat a changé"; fails=$((fails + 1)); }; }
else
    echo "ÉCHEC  le module n'a pas redémarré après l'arrêt provoqué"; tail -15 "$C"
    fails=$((fails + 1))
fi
echo "page de configuration : $fails échec(s)"
[ "$fails" = 0 ]
