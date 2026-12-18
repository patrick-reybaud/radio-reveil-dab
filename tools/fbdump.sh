#!/bin/sh
# Lit le framebuffer RGB565 de la carte par SWD et l'enregistre en PNG : fbdump.sh sortie.png
set -e
DIR="$(cd "$(dirname "$0")/.." && pwd)"
ADDR=$(arm-none-eabi-nm "$DIR/firmware/build/radio_reveil.elf" 2>/dev/null | awk '/ framebuffer$/{print "0x"$1}')
[ -n "$ADDR" ] || ADDR=$(/usr/local/arm-gnu-toolchain/bin/arm-none-eabi-nm "$DIR/firmware/build/radio_reveil.elf" | awk '/ framebuffer$/{print "0x"$1}')
# STM32_Programmer_CLI : celui de STM32CubeIDE, sinon celui de l'extension STM32Cube de VS Code
CLI=$(ls -d /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.macos64_*/tools/bin/STM32_Programmer_CLI \
        "$HOME/Library/Application Support/stm32cube/bundles/programmer"/*/bin/STM32_Programmer_CLI 2>/dev/null | sort | tail -1)
[ -n "$CLI" ] || { echo "STM32_Programmer_CLI introuvable" >&2; exit 1; }
TMP=$(mktemp -d)
# Sonde de la carte par numéro de série : une autre ST-LINK peut être branchée
SN=$(awk '/^RadioReveil/{print $2}' "$DIR/scripts/flash/probes.tsv")
"$CLI" -c port=SWD ${SN:+sn=$SN} mode=HOTPLUG -u "$ADDR" 768000 "$TMP/fb.bin" > /dev/null
"$DIR/dab_test/.venv/bin/python" - "$TMP/fb.bin" "$1" <<'PY'
import struct, sys, zlib
raw = open(sys.argv[1], "rb").read()
w, h = 800, 480
rows = []
for y in range(h):
    line = bytearray(b"\0")
    for x in range(w):
        v = raw[2 * (y * w + x)] | raw[2 * (y * w + x) + 1] << 8
        line += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    rows.append(bytes(line))
def chunk(t, d):
    c = struct.pack(">I", len(d)) + t + d
    return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) \
    + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + chunk(b"IEND", b"")
open(sys.argv[2], "wb").write(png)
PY
rm -rf "$TMP"
echo "$1"
