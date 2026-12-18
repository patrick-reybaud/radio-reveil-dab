#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: scripts/flash/flash.sh
       scripts/flash/flash.sh --boot
       scripts/flash/flash.sh --check
       scripts/flash/flash.sh --probes
       scripts/flash/flash.sh --help

  (sans option)  Recompile ce qui a changé, puis flashe firmware/build/radio_reveil.elf
                 sur le M7 et redémarre la carte.
  --boot         Flashe aussi le chargeur de démarrage (firmware/build/boot.elf, premier
                 secteur de la flash). Il installe ensuite les mises à jour reçues sans fil
                 et n'est jamais réécrit par elles : à refaire quand boot/boot.c change, et
                 une dernière fois avant de fermer le boîtier.
  --check        Vérifie la sonde et l'UID de la carte sans flasher.
  --probes       Affiche les associations et les sondes actuellement visibles.
  --help         Affiche cette aide.

Le build incrémental (CMake + Ninja dans firmware/build) est lancé avant chaque
flash (RADIO_CLEAN=1 pour tout recompiler).
Le flash exige la sonde ST-LINK de la STM32H747I-DISCO et l'UID STM32 enregistrés
dans scripts/flash/probes.tsv. Le contrôle UID et le flash utilisent la même session
OpenOCD pour éviter de sélectionner une autre carte entre les deux opérations.
Le flash se connecte sous reset : il marche aussi quand la radio dort en mode Stop
(veille), où la sonde ne peut plus s'attacher.
Prérequis : OpenOCD, CMake, Ninja et la chaîne arm-none-eabi pour compiler.
EOF
}

if [[ $# -gt 1 ]]; then
    usage >&2
    exit 2
fi

check_only=false
with_boot=false
case "${1:-}" in
    '') ;;
    --boot) with_boot=true ;;
    --help)
        usage
        exit 0
        ;;
    --check) check_only=true ;;
    --probes)
        project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
        cat "$project_root/scripts/flash/probes.tsv"
        if command -v st-info >/dev/null 2>&1; then
            printf '\nSondes ST-Link visibles :\n'
            st-info --probe 2>/dev/null | grep -E '^ *(version|serial|chipid|dev-type):'
        fi
        exit 0
        ;;
    *)
        printf 'Argument inconnu : %s\n' "$1" >&2
        usage >&2
        exit 2
        ;;
esac

if ! command -v openocd >/dev/null 2>&1; then
    printf 'Outil requis introuvable : openocd\n' >&2
    exit 1
fi

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$project_root"

expected_serial=
expected_uid=
while read -r board serial uid extra; do
    [[ -z "$board" || "$board" == \#* ]] && continue
    if [[ -n "${extra:-}" ]]; then
        printf 'Ligne invalide dans scripts/flash/probes.tsv : %s\n' "$board" >&2
        exit 1
    fi
    if [[ "$board" == RadioReveil ]]; then
        if [[ -n "$expected_serial" ]]; then
            printf 'Association RadioReveil dupliquée dans scripts/flash/probes.tsv\n' >&2
            exit 1
        fi
        expected_serial=$serial
        expected_uid=$uid
    fi
done < "$project_root/scripts/flash/probes.tsv"

if [[ ! "$expected_serial" =~ ^[0-9A-Fa-f]{24}$ ||
      ! "$expected_uid" =~ ^[0-9A-Fa-f]{24}$ ]]; then
    printf 'Association RadioReveil absente ou incomplète dans scripts/flash/probes.tsv\n' >&2
    exit 1
fi
expected_serial=$(printf '%s' "$expected_serial" | tr '[:lower:]' '[:upper:]')
expected_uid=$(printf '%s' "$expected_uid" | tr '[:lower:]' '[:upper:]')

if [[ "$check_only" == false ]]; then
    for tool in cmake ninja; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            printf 'Outil requis introuvable : %s\n' "$tool" >&2
            exit 1
        fi
    done
    build_dir="$project_root/firmware/build"
    elf="$build_dir/radio_reveil.elf"
    printf 'Recompilation avant flash...\n'
    if [[ "${RADIO_CLEAN:-0}" == 1 ]]; then
        rm -rf "$build_dir"
    fi
    if [[ ! -f "$build_dir/build.ninja" ]]; then
        cmake -S "$project_root/firmware" -B "$build_dir" -G Ninja
    fi
    ninja -C "$build_dir"

    if [[ ! -s "$elf" ]]; then
        printf 'Firmware introuvable après compilation : %s\n' "$elf" >&2
        exit 1
    fi
fi

uid_check='set words [read_memory 0x1FF1E800 32 3]; '
uid_check+='set observed [format "%08X%08X%08X" [lindex $words 0] [lindex $words 1] [lindex $words 2]]; '
uid_check+="if {\$observed ne \"$expected_uid\"} {error \"Flash refusé : UID STM32 inattendu (\$observed)\"}; "
uid_check+='puts "Identité radio-réveil vérifiée : $observed"'
if [[ "$check_only" == true ]]; then
    printf 'Vérification radio-réveil : sonde %s, MCU %s\n' "$expected_serial" "$expected_uid"
    openocd -f interface/stlink.cfg -c "adapter serial $expected_serial" \
        -f target/stm32h7x_dual_bank.cfg -c init -c "$uid_check" -c shutdown
else
    printf 'Flash vers le radio-réveil : sonde %s, MCU %s\n' "$expected_serial" "$expected_uid"
    boot_cmd=()
    if [[ "$with_boot" == true ]]; then
        boot_elf="$build_dir/boot.elf"
        if [[ ! -s "$boot_elf" ]]; then
            printf 'Chargeur de démarrage introuvable après compilation : %s\n' "$boot_elf" >&2
            exit 1
        fi
        boot_cmd=(-c "program {$boot_elf} verify")
    fi
    openocd -f interface/stlink.cfg -c "adapter serial $expected_serial" \
        -f target/stm32h7x_dual_bank.cfg \
        -c "reset_config srst_only srst_nogate connect_assert_srst" -c init -c "reset halt" \
        -c "$uid_check" ${boot_cmd[@]+"${boot_cmd[@]}"} \
        -c "program {$elf} verify reset exit"
fi
