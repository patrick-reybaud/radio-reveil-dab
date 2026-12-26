#!/bin/sh
# Capture de tous les écrans du simulateur dans screenshots/ (stockage temporaire neuf).
set -e
cd "$(dirname "$0")"
export RADIO_SIM_DIR="$(mktemp -d)"
mkdir -p screenshots
for s in ${*:-radio standby ringing stations alarms alarm_edit settings settings_display \
         settings_sound settings_stations settings_bt settings_wifi settings_info eq duo bruit fx github maj wifi clavier bug \
         replay replay_find replay_favs web web_find web_top scan scan_running presets timer timer_done}; do
    case $s in replay*) export SIM_SID=F201 ;; *) unset SIM_SID ;; esac  # une station qui a un catalogue
    case $s in maj) export SIM_MAJ=ready ;; *) unset SIM_MAJ ;; esac     # la page est en ligne
    case $s in settings_wifi) export SIM_WIFI=relie ;; *) unset SIM_WIFI ;; esac
    case $s in wifi) export SIM_WIFI_VITE=1 ;; *) unset SIM_WIFI_VITE ;; esac   # la liste est déjà là
    ./build/radio_sim --screenshot "$s" "screenshots/$s.png" >/dev/null
done
rm -rf "$RADIO_SIM_DIR"
