#!/bin/sh
# Construit le banc et le fait tourner dans QEMU jusqu'au redémarrage du module, ou 10 minutes au plus
set -e
cd "$(dirname "$0")"
B=${BUILD:-build}
Q=${QEMU:-qemu-system-xtensa}
mkdir -p "$B"
J="$B/construction.log"
# MAJ_TAG n'est lu qu'à la configuration : on la refait quand l'étiquette change, sinon le banc
# essaierait la version d'avant sans le dire
T="$B/etiquette"
echo "version essayée : ${MAJ_TAG:-la dernière publiée}"
if [ -f "$B/CMakeCache.txt" ] && { [ ! -f "$T" ] || [ "$(cat "$T")" != "${MAJ_TAG:-}" ]; }; then
    idf.py -B "$B" -D SDKCONFIG="$B/sdkconfig" reconfigure > "$J" 2>&1 || { grep -E "error|Error" "$J" | head; exit 1; }
fi
printf '%s' "${MAJ_TAG:-}" > "$T"
idf.py -B "$B" -D SDKCONFIG="$B/sdkconfig" build > "$J" 2>&1 || { grep -E "error|Error" "$J" | head; exit 1; }
(cd "$B" && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args > /dev/null)
exec "$Q" -nographic -machine esp32 -m 4M -drive file="$B/flash.bin",if=mtd,format=raw \
    -nic user,model=open_eth -global driver=timer.esp32.timg,property=wdt_disable,value=true -serial mon:stdio
