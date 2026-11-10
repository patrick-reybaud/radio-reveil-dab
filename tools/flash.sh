#!/bin/sh
# Flashe le firmware du M7 via le ST-LINK de la carte et redémarre.
set -e
ELF="$(cd "$(dirname "$0")/../firmware/build" && pwd)/radio_reveil.elf"
CLI=$(ls -d /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.macos64_*/tools/bin/STM32_Programmer_CLI 2>/dev/null | sort | tail -1)
[ -x "$CLI" ] || CLI=STM32_Programmer_CLI
"$CLI" -c port=SWD mode=UR -w "$ELF" -v -rst | grep -E "Error|error|verified|Download verified|Start operation achieved" || true
