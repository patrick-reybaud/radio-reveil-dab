# Page de configuration du module sur un ESP32 émulé (QEMU d'Espressif) : voir README.md
cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.14.0")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(bt_modem)
