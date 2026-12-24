#!/bin/sh
# Radios en ligne face aux vrais serveurs (make -C tests/replay web) : rien de ce qui est téléchargé
# ici n'est gardé ailleurs que dans le dossier de construction.
#   - l'annuaire radio-browser.info : quatre vraies réponses, lues par le code du module ; ce qu'il y
#     trouve est comparé à ce qu'y compte un autre programme (compte_annuaire.py) ;
#   - quelques stations : trente secondes de leur flux, reconnues par le code du module, puis
#     écoutées comme un direct par le lecteur de la radio (vrais décodeurs).
set -e
cd "$(dirname "$0")"
B=${1:-build}
W="$B/web"
mkdir -p "$W"
AGENT="radio-reveil (essais)"
API="https://all.api.radio-browser.info/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=200"
SECS=30

echo "== annuaire"
set --
for q in "name=fip" "name=france%20inter" "name=radio" "countrycode=FR" "name=zzzzqqqq"; do
    f="$W/annuaire_$(echo "$q" | tr -c 'a-zA-Z0-9\n' '_').json"
    curl -s -m 40 -A "$AGENT" "$API&$q" -o "$f"
    # shellcheck disable=SC2046
    set -- "$@" --annuaire "$f" $(python3 -I compte_annuaire.py "$f")
done

echo "== flux ($SECS s chacun)"
# nom, genre attendu (M : MP3, A : AAC, L : liste de lecture), adresse
while read -r name kind url; do
    [ -n "$name" ] || continue
    ( curl -s -L -m "$SECS" -A "$AGENT" -o "$W/$name.bin" "$url" || true ) &
done <<LISTE
franceinter      M https://icecast.radiofrance.fr/franceinter-midfi.mp3
monpetitinter    M https://icecast.radiofrance.fr/monpetitfranceinter-midfi.mp3
fip_aac          A https://icecast.radiofrance.fr/fip-hifi.aac
franceinfo_lofi  A https://icecast.radiofrance.fr/franceinfo-lofi.aac
rfi_22k          M https://rfiafrique64k.ice.infomaniak.ch/rfimonde-64.mp3
bbc_24k          M https://stream.live.vc.bbcmedia.co.uk/bbc_world_service
nova             M https://novazz.ice.infomaniak.ch/novazz-128.mp3
paradise_aac     A http://stream.radioparadise.com/aac-128
hls              L https://stream.radiofrance.fr/fip/fip_hifi.m3u8
LISTE
wait
direct=""
for f in franceinter:M monpetitinter:M fip_aac:A franceinfo_lofi:A rfi_22k:M bbc_24k:M nova:M paradise_aac:A hls:L; do
    name=${f%:*}
    kind=${f#*:}
    set -- "$@" --flux "$W/$name.bin" "$kind"
    [ "$kind" = L ] && continue
    # durée vraie du son capté : le serveur donne d'abord quelques secondes d'avance
    dur=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$W/$name.bin" | cut -d. -f1)
    direct="$direct --direct $W/$name.bin $kind ${dur:-$SECS}"
done
"$B/test_wradio" annuaire_essai.json "$B/essai.mp3" "$B/essai.aac" "$B/essai_44.aac" "$@"
echo "== écoute par le lecteur de la radio"
# shellcheck disable=SC2086
"$B/test_player" "$B/essai.mp3" $direct | grep -v "^   \|^lecture\|^radio en ligne en"
