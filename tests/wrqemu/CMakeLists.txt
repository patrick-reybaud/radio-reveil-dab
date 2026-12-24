# Radios en ligne sur un ESP32 émulé (QEMU d'Espressif), face aux vrais serveurs : voir README.md
cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.0.0")
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(banc_radios)
