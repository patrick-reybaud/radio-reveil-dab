# Simulateur Mac de l'interface du radio-réveil (LVGL + SDL2) et tests hôte.
#   cmake -B build -G Ninja && ninja -C build && ./build/radio_sim
cmake_minimum_required(VERSION 3.20)
project(radio_reveil_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set(APP ${FW}/App)
set(LVGL_DIR ${FW}/Middlewares/Third_Party/lvgl)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

# LVGL (bibliothèque tierce, non modifiée)
file(GLOB_RECURSE LVGL_SRC CONFIGURE_DEPENDS ${LVGL_DIR}/src/*.c)
add_library(lvgl STATIC ${LVGL_SRC})
target_include_directories(lvgl PUBLIC ${LVGL_DIR} ${CMAKE_CURRENT_SOURCE_DIR} ${SDL2_INCLUDE_DIRS})
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
target_compile_options(lvgl PRIVATE -w)

# Code portable du radio-réveil
file(GLOB UI_SRC CONFIGURE_DEPENDS ${APP}/ui/*.c)
file(GLOB FONT_SRC CONFIGURE_DEPENDS ${APP}/ui/fonts/*.c)
set(LOGIC_SRC
  ${APP}/audio/tones.c
  ${APP}/audio/eq.c
  ${APP}/audio/duo.c
  ${APP}/audio/fx.c
  ${APP}/app/app.c
  ${APP}/clock/tz_europe.c
  ${APP}/storage/settings.c
  ${APP}/storage/spkprof.c
  ${APP}/storage/stations.c
  ${APP}/storage/blob.c)
set(APP_INC ${APP}/audio ${APP}/radio ${APP}/storage ${APP}/clock ${APP}/app ${APP}/ui ${APP}/bt ${APP}/replay
  ${FW}/Middlewares/Third_Party/minimp3)
set(WARN -Wall -Wextra -Wshadow -Wno-unused-parameter)

add_executable(radio_sim
  main.c radio_sim.c bt_sim.c wifi_sim.c maj_sim.c bug_sim.c replay_sim.c ${APP}/replay/rpcat.c ${APP}/replay/rpfav.c
  ${APP}/replay/wrcat.c ${APP}/replay/wrfav.c clock_sim.c storage_file.c
  ${APP}/audio/sons.c ${APP}/bt/resample.c extflash_sim.c mp3_sim.c sons_sim.c
  platform_sim.c ${APP}/bt/majauto.c ${APP}/bt/duoctl.c ${APP}/bt/telctl.c
  ${UI_SRC} ${FONT_SRC} ${LOGIC_SRC})
target_include_directories(radio_sim PRIVATE ${APP_INC} ${CMAKE_CURRENT_SOURCE_DIR}/stubs)
# Version du micrologiciel : celle de la carte, que majauto.c compare aux versions publiées
file(STRINGS ${FW}/CM7/Core/Inc/main.h FW_LINE REGEX "define FW_VERSION")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" FW_VER "${FW_LINE}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FW}/CM7/Core/Inc/main.h)
target_compile_options(radio_sim PRIVATE ${WARN})
set_source_files_properties(${FONT_SRC} PROPERTIES COMPILE_OPTIONS -w)
target_compile_definitions(radio_sim PRIVATE
  SIM_STATIONS_JSON="${CMAKE_CURRENT_SOURCE_DIR}/../dab_test/stations.json" SIM_FW_VERSION="${FW_VER}")
target_link_directories(radio_sim PRIVATE ${SDL2_LIBRARY_DIRS})
target_link_libraries(radio_sim PRIVATE lvgl ${SDL2_LIBRARIES})

# Tests hôte (sans LVGL ni SDL)
enable_testing()
add_executable(test_clock tests/test_clock.c ${APP}/clock/tz_europe.c)
target_include_directories(test_clock PRIVATE ${APP_INC})
target_compile_options(test_clock PRIVATE ${WARN})
add_test(NAME clock_vs_zoneinfo
  COMMAND sh -c "python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/gen_tz_vectors.py | $<TARGET_FILE:test_clock>")

add_executable(test_app tests/test_app.c tests/stubs.c ${APP}/replay/wrfav.c ${LOGIC_SRC})
target_include_directories(test_app PRIVATE ${APP_INC} ${CMAKE_CURRENT_SOURCE_DIR}/stubs ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_app PRIVATE ${WARN})
add_test(NAME app_alarms COMMAND test_app)
add_test(NAME toucher COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_touch.py $<TARGET_FILE:radio_sim>)
# Textes coupés par « … » : reconnus inchangés, pour ne pas redessiner l'écran sans raison
add_executable(test_label tests/test_label.c ${APP}/ui/ui_text.c ${FONT_SRC})
target_compile_options(test_label PRIVATE ${WARN})
target_link_libraries(test_label PRIVATE lvgl)
add_test(NAME textes_coupes COMMAND test_label)
