# Mise à jour par GitHub sur un ESP32 émulé (QEMU d'Espressif) : voir README.md
cmake_minimum_required(VERSION 3.16)
# Même nom que le vrai module : update.c n'accepte que ses fichiers. Version ancienne, pour que la
# version publiée soit plus récente.
set(PROJECT_VER "0.1.0")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(bt_modem)
