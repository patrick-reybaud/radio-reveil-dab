# Modem Bluetooth du radio-réveil : ESP32-Audio-Kit V2.2 (ESP-IDF 5.5, pile Bluetooth BTstack)
cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "0.12.0")

# BTstack (BlueKitchen) est un dépôt à part, rangé à côté d'ESP-IDF : ~/esp/btstack, ou là où
# pointe BTSTACK_ROOT. Version et installation : README.md.
if(NOT DEFINED ENV{BTSTACK_ROOT})
    set(ENV{BTSTACK_ROOT} "$ENV{HOME}/esp/btstack")
endif()
if(NOT EXISTS "$ENV{BTSTACK_ROOT}/port/esp32/components/btstack/cmake/BTstack_project.cmake")
    message(FATAL_ERROR "BTstack introuvable dans $ENV{BTSTACK_ROOT} : voir esp32/README.md")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include($ENV{BTSTACK_ROOT}/port/esp32/components/btstack/cmake/BTstack_project.cmake)
# Le fichier est publié sur GitHub : pas de chemins de ce Mac dedans. ESP-IDF s'en charge pour les
# siens et pour le projet, pas pour BTstack, rangé ailleurs.
idf_build_set_property(COMPILE_OPTIONS "-fmacro-prefix-map=$ENV{BTSTACK_ROOT}=/BTSTACK" APPEND)
project(bt_modem)
