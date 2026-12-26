#!/bin/sh
# La déclaration d'un bug face au vrai GitHub, depuis l'ESP32 émulé : la connexion chiffrée à
# api.github.com avec les autorités que le module connaît, et ce qu'il reste de pile à la tâche qui la
# fait. Rien n'est créé : le jeton déposé est inventé, GitHub le refuse (401), et c'est ce refus qu'on
# attend. Il faut un accès à Internet.
#   . ~/esp/esp-idf/export.sh && ./github_vrai.sh         BUILD=<dossier> pour construire ailleurs
set -e
cd "$(dirname "$0")"
B=${BUILD:-build/vrai}
Q=${QEMU:-qemu-system-xtensa}
PORT=${PORT:-8079}
mkdir -p "$B"
idf.py -B "$B" -D SDKCONFIG="$B/sdkconfig" -D BUG_VRAI=1 build > "$B/construction.log" 2>&1 || { grep -E "error|Error" "$B/construction.log" | head; exit 1; }
(cd "$B" && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args > /dev/null)
C="$B/console.log"
: > "$C"
"$Q" -nographic -machine esp32 -m 4M -drive file="$B/flash.bin",if=mtd,format=raw \
    -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:$PORT-:80 \
    -global driver=timer.esp32.timg,property=wdt_disable,value=true -serial file:"$C" -monitor none &
QPID=$!
trap 'kill $QPID 2>/dev/null' EXIT
for i in $(seq 1 60); do grep -q "^PRÊT" "$C" && break; sleep 1; done
grep -q "^PRÊT" "$C" || { echo "ÉCHEC : le banc n'a pas démarré"; tail -20 "$C"; exit 1; }
A="http://127.0.0.1:$PORT"
H="Host: 10.0.2.15"
fails=0
curl -s -m 20 -H "$H" -H "X-Tuner: 1" --data "github_pat_jeton_invente_0123456789abcdefghij" "$A/ghjeton" | grep -q "enregistré" \
    || { echo "ÉCHEC  le jeton n'a pas été pris"; fails=1; }
etat=""
for i in $(seq 1 60); do
    etat=$(curl -s -m 10 -H "$H" "$A/status" | sed 's/.*"gh":"\([^"]*\)".*/\1/')
    [ "$etat" != "enregistré, vérification en cours" ] && [ "$etat" != "enregistré" ] && break
    sleep 1
done
if [ "$etat" = "enregistré, mais refusé par GitHub" ]; then
    echo "BON    api.github.com joint en HTTPS, certificat accepté, jeton inventé refusé (401)"
else
    echo "ÉCHEC  état du jeton : « $etat »"; grep -E "bug:|esp-tls|mbedtls|HTTP_CLIENT" "$C" | tail -8; fails=$((fails + 1))
fi
sleep 2
marge=$(grep "^tâche maj" "$C" | tail -1 | sed 's/[^0-9]*\([0-9]*\).*/\1/')
[ "${marge:-0}" -ge 1000 ] && echo "BON    pile de la tâche qui parle à GitHub, connexion chiffrée comprise : $marge octets de marge sur 8192" \
    || { echo "ÉCHEC  pile de la tâche qui parle à GitHub : ${marge:-?} octets de marge"; fails=$((fails + 1)); }
grep -q "Guru Meditation\|abort()\|Backtrace" "$C" && { echo "ÉCHEC  le module s'est arrêté"; fails=$((fails + 1)); }
echo "vrai GitHub : $fails échec(s)"
[ "$fails" = 0 ]
