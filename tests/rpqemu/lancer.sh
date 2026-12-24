#!/bin/sh
# Construit le banc et le fait tourner dans QEMU. La clé de l'Open API est lue dans .radiofrance_local
# (à la racine du dépôt, jamais versionné) ; elle n'est ni affichée ni écrite ailleurs que dans le
# dossier de construction.
set -e
cd "$(dirname "$0")"
B=${BUILD:-build}
Q=${QEMU:-qemu-system-xtensa}
K=../../.radiofrance_local
[ -f "$K" ] || { echo "pas de clé : $K"; exit 1; }
RF_KEY=$(tr -d ' \n\r' < "$K")
BANC_NOW=$(date +%s)
export RF_KEY BANC_NOW
mkdir -p "$B"
J="$B/construction.log"
idf.py -B "$B" -D SDKCONFIG="$B/sdkconfig" build > "$J" 2>&1 || { grep -E "error|Error" "$J" | head; exit 1; }
(cd "$B" && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args > /dev/null)
exec "$Q" -nographic -machine esp32 -m 4M -drive file="$B/flash.bin",if=mtd,format=raw \
    -nic user,model=open_eth -global driver=timer.esp32.timg,property=wdt_disable,value=true -serial mon:stdio
