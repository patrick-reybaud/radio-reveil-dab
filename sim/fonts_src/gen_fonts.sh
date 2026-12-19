#!/bin/sh
# Régénère les polices LVGL de l'interface (App/ui/fonts/) avec lv_font_conv.
# Sources : Montserrat (OFL, github.com/JulietaUla/Montserrat) et FontAwesome 5 (fourni par LVGL).
set -e
cd "$(dirname "$0")"
OUT=../../firmware/App/ui/fonts
CONV="npx -y lv_font_conv@1.5.3 --no-compress --no-prefilter --bpp 4 --format lvgl --lv-include lvgl.h"
# Symboles FontAwesome utilisés (cf. App/ui/ui_symbols.h)
SYM="0xF04B,0xF04C,0xF04D,0xF048,0xF051,0xF028,0xF026,0xF027,0xF0F3,0xF013,0xF00B,0xF00C,0xF00D,0xF015,0xF021,0xF012,0xF186,0xF017,0xF005,0xF067,0xF068,0xF053,0xF054,0xF077,0xF078,0xF304,0xF2ED,0xF011,0xF185,0xF001,0xF04E,0xF04A,0xF0C7,0xF002,0xF03E,0xF1F6,0xF06A,0xF071,0xF2F1,0xF519,0xF0E7,0xF2F2,0xF293,0xF0D0,0xF2EA,0xF2F9,0xF079,0xF72E,0xF55A,0xF1EB,0xF06E,0xF070,0xF023,0xF062,0xF084"
# ASCII, Latin-1, Latin étendu A, tirets, guillemets, puce, points de suspension, €, moins, ‰
TXT="0x20-0x7E,0xA0-0x17F,0x2013-0x2014,0x2018-0x201E,0x2022,0x2026,0x20AC,0x2212,0x2030"
text_font() { $CONV --size "$3" --font "$2" -r "$TXT" --font FontAwesome5.woff -r "$SYM" --lv-font-name "$1" -o "$OUT/$1.c"; }
text_font ui_font_16 Montserrat-Medium.ttf 16
text_font ui_font_20 Montserrat-Medium.ttf 20
text_font ui_font_28 Montserrat-SemiBold.ttf 28
text_font ui_font_36 Montserrat-SemiBold.ttf 36
# Chiffres seuls pour les horloges
$CONV --size 56 --font Montserrat-Medium.ttf -r 0x20,0x30-0x3A,0x2D --lv-font-name ui_font_clock56 -o "$OUT/ui_font_clock56.c"
$CONV --size 170 --font Montserrat-Light.ttf -r 0x20,0x30-0x3A --lv-font-name ui_font_clock170 -o "$OUT/ui_font_clock170.c"
