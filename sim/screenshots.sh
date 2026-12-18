#!/bin/sh
# Capture de tous les écrans du simulateur dans screenshots/ (stockage temporaire neuf).
set -e
cd "$(dirname "$0")"
export RADIO_SIM_DIR="$(mktemp -d)"
mkdir -p screenshots
for s in ${*:-radio standby ringing stations alarms alarm_edit settings settings_display \
         settings_sound settings_stations settings_bt settings_info eq bruit maj replay scan scan_running presets timer timer_done}; do
    case $s in replay) export SIM_SID=F201 ;; *) unset SIM_SID ;; esac   # une station qui a un catalogue
    case $s in maj) export SIM_MAJ=ready ;; *) unset SIM_MAJ ;; esac     # la page est en ligne
    ./build/radio_sim --screenshot "$s" "screenshots/$s.png" >/dev/null
done
rm -rf "$RADIO_SIM_DIR"
