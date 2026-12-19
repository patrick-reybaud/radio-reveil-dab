#!/bin/sh
# Fabrique dans $1 une fiche signée (fiche.txt), la clé publique qui va avec (cle.pub) et celle de
# quelqu'un d'autre (autre.pub).
set -e
cd "$1"
for k in cle autre; do
    openssl ecparam -name prime256v1 -genkey -noout -out "$k.pem"
    openssl ec -in "$k.pem" -pubout -out "$k.pub" 2>/dev/null
done
radio=$(printf '11%.0s' $(seq 32))
module=$(printf 'ab%.0s' $(seq 32))
cat > corps.txt <<FIN
RRMAJ1
tag v1.2.3
radio 1.2.3 1140248 $radio
module 1.1.0 1335808 $module
note Réveils, écran et effets
FIN
openssl dgst -sha256 -sign cle.pem -out sig.bin corps.txt
{ cat corps.txt; printf 'sig %s\n' "$(xxd -p sig.bin | tr -d '\n')"; } > fiche.txt
