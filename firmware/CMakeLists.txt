cmake_minimum_required(VERSION 3.22)

set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

project(radio_reveil C ASM)
set(CMAKE_EXECUTABLE_SUFFIX_C .elf)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(MCU_FLAGS -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
set(CMAKE_C_FLAGS_RELWITHDEBINFO "-O2 -g3")
# Le fichier est publié sur GitHub : les messages d'assertion n'y portent pas les chemins de ce Mac
add_compile_options(-fmacro-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=.)
set(CMAKE_C_FLAGS_DEBUG "-Og -g3")

set(CUBE ${CMAKE_CURRENT_SOURCE_DIR}/Drivers)
set(MW ${CMAKE_CURRENT_SOURCE_DIR}/Middlewares)
set(APP ${CMAKE_CURRENT_SOURCE_DIR}/App)

# --- Bibliothèques tierces : compilées sans les avertissements du projet -------
file(GLOB HAL_SRC ${CUBE}/STM32H7xx_HAL_Driver/Src/*.c)
list(FILTER HAL_SRC EXCLUDE REGEX ".*_template\\.c$")

set(BSP_SRC
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery.c
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery_bus.c
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery_sdram.c
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery_ts.c
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery_audio.c
  ${CUBE}/BSP/STM32H747I-DISCO/stm32h747i_discovery_qspi.c
  ${CUBE}/BSP/Components/is42s32800j/is42s32800j.c
  ${CUBE}/BSP/Components/ft6x06/ft6x06.c
  ${CUBE}/BSP/Components/ft6x06/ft6x06_reg.c
  ${CUBE}/BSP/Components/otm8009a/otm8009a.c
  ${CUBE}/BSP/Components/otm8009a/otm8009a_reg.c
  ${CUBE}/BSP/Components/nt35510/nt35510.c
  ${CUBE}/BSP/Components/nt35510/nt35510_reg.c
  ${CUBE}/BSP/Components/wm8994/wm8994.c
  ${CUBE}/BSP/Components/wm8994/wm8994_reg.c
  ${CUBE}/BSP/Components/mt25tl01g/mt25tl01g.c
)

set(RTOS ${MW}/Third_Party/FreeRTOS/Source)
set(RTOS_SRC
  ${RTOS}/tasks.c ${RTOS}/queue.c ${RTOS}/list.c ${RTOS}/timers.c
  ${RTOS}/event_groups.c ${RTOS}/stream_buffer.c
  ${RTOS}/portable/GCC/ARM_CM7/r0p1/port.c
  ${RTOS}/portable/MemMang/heap_4.c
)

set(COMMON_INC
  ${CMAKE_CURRENT_SOURCE_DIR}/CM7/Core/Inc
  ${CUBE}/CMSIS/Include
  ${CUBE}/CMSIS/Device/ST/STM32H7xx/Include
  ${CUBE}/STM32H7xx_HAL_Driver/Inc
  ${CUBE}/BSP/STM32H747I-DISCO
  ${CUBE}/BSP/Components/Common
  ${CUBE}/BSP/Components/nt35510
  ${CUBE}/BSP/Components/otm8009a
  ${RTOS}/include
  ${RTOS}/portable/GCC/ARM_CM7/r0p1
  ${APP}/drivers
  ${MW}/ST/STM32_Audio/Addons/PDM/Inc
)
set(COMMON_DEFS STM32H747xx CORE_CM7 USE_HAL_DRIVER USE_STM32H747I_DISCO USE_PWR_DIRECT_SMPS_SUPPLY
  LV_CONF_INCLUDE_SIMPLE)

set(LVGL ${MW}/Third_Party/lvgl)
file(GLOB_RECURSE LVGL_SRC ${LVGL}/src/*.c)
list(APPEND COMMON_INC ${LVGL})

set(USBH ${MW}/ST/STM32_USB_Host_Library/Core)
set(USBH_SRC ${USBH}/Src/usbh_core.c ${USBH}/Src/usbh_ctlreq.c ${USBH}/Src/usbh_ioreq.c ${USBH}/Src/usbh_pipes.c)
list(APPEND COMMON_INC ${USBH}/Inc ${APP}/usb)

add_library(vendor STATIC ${HAL_SRC} ${BSP_SRC} ${RTOS_SRC} ${LVGL_SRC} ${USBH_SRC})
target_include_directories(vendor PUBLIC ${COMMON_INC})
target_compile_definitions(vendor PUBLIC ${COMMON_DEFS})
target_compile_options(vendor PRIVATE ${MCU_FLAGS} -ffunction-sections -fdata-sections -w)

# FAAD2 : décodeur HE-AAC v2, limité au DAB+ (FAAD_DAB_ONLY, cf. libfaad/common.h)
set(FAAD ${MW}/Third_Party/faad2)
file(GLOB FAAD_SRC ${FAAD}/libfaad/*.c)
add_library(faad STATIC ${FAAD_SRC})
target_include_directories(faad PUBLIC ${FAAD}/include PRIVATE ${FAAD}/libfaad)
target_compile_definitions(faad PRIVATE FAAD_DAB_ONLY HAVE_STRING_H=1 HAVE_MEMCPY=1 HAVE_LRINTF=1
  PACKAGE_VERSION="2.11.2" malloc=faad_port_malloc free=faad_port_free)
target_compile_options(faad PRIVATE ${MCU_FLAGS} -O2 -ffunction-sections -fdata-sections -w)

# --- Application ---
file(GLOB UI_SRC ${APP}/ui/*.c)
file(GLOB FONT_SRC ${APP}/ui/fonts/*.c)
add_library(fonts STATIC ${FONT_SRC})
target_include_directories(fonts PRIVATE ${COMMON_INC})
target_compile_definitions(fonts PRIVATE ${COMMON_DEFS})
target_compile_options(fonts PRIVATE ${MCU_FLAGS} -fdata-sections -w)
set(APP_SRC
  CM7/startup_stm32h747xx.s
  CM7/Core/Src/main.c
  CM7/Core/Src/stm32h7xx_it.c
  CM7/Core/Src/system_stm32h7xx.c
  CM7/Core/Src/hal_timebase_tim.c
  CM7/Core/Src/syscalls.c
  ${APP}/drivers/log.c
  ${APP}/drivers/display.c
  ${APP}/drivers/touch.c
  ${APP}/drivers/i2c_bus.c
  ${APP}/usb/usbh_conf.c
  ${APP}/usb/usbh_c100.c
  ${APP}/radio/accord.c
  ${APP}/radio/c100.c
  ${APP}/radio/radio.c
  ${APP}/radio/slide.c
  ${APP}/audio/audio_out.c
  ${APP}/audio/duo.c
  ${APP}/audio/bips.c
  ${APP}/audio/amp.c
  ${APP}/audio/eq.c
  ${APP}/audio/fx.c
  ${APP}/audio/timeshift.c
  ${APP}/audio/faad_alloc.c
  ${APP}/audio/tones.c
  ${APP}/audio/sons.c
  ${APP}/dab/dab_crc.c
  ${APP}/dab/dab_rs.c
  ${APP}/dab/dab_charset.c
  ${APP}/dab/dab_fic.c
  ${APP}/dab/dab_superframe.c
  ${APP}/dab/dab_pad.c
  ${APP}/storage/blob.c
  ${APP}/storage/settings.c
  ${APP}/storage/spkprof.c
  ${APP}/storage/stations.c
  ${APP}/storage/storage_flash.c
  ${APP}/storage/extflash.c
  ${APP}/storage/journal.c
  ${APP}/clock/tz_europe.c
  ${APP}/clock/clock_rtc.c
  ${APP}/power/platform_board.c
  ${APP}/power/power.c
  ${APP}/power/cpugov.c
  ${APP}/power/cpuclk.c
  ${APP}/power/ethphy.c
  ${APP}/drivers/input.c
  ${APP}/drivers/shell.c
  ${APP}/bt/btlink.c
  ${APP}/bt/fwupdate.c
  ${APP}/bt/jrnlink.c
  ${APP}/bt/majauto.c
  ${APP}/bt/btaudio.c
  ${APP}/bt/btctl.c
  ${APP}/bt/wifictl.c
  ${APP}/bt/bugctl.c
  ${APP}/bt/duoctl.c
  ${APP}/bt/telctl.c
  ${APP}/bt/btspk.c
  ${APP}/bt/resample.c
  ${APP}/replay/rpchan.c
  ${APP}/replay/rpcat.c
  ${APP}/replay/rpfav.c
  ${APP}/replay/rpplayer.c
  ${APP}/replay/wrcat.c
  ${APP}/replay/wrfav.c
  ${APP}/app/app.c
  ${APP}/app/etat.c
  ${UI_SRC}
)

add_executable(radio_reveil ${APP_SRC})
target_include_directories(radio_reveil PRIVATE ${APP}/radio ${APP}/audio ${APP}/dab ${APP}/storage ${APP}/clock
  ${APP}/app ${APP}/ui ${APP}/power ${APP}/bt ${APP}/replay ${MW}/Third_Party/minimp3)
# Grandes zones du replay en SDRAM
set_source_files_properties(${APP}/replay/rpcat.c ${APP}/replay/rpfav.c ${APP}/replay/wrcat.c ${APP}/replay/wrfav.c PROPERTIES
  COMPILE_DEFINITIONS "RP_BIG=__attribute__((section(\".sdram\")))")
# Sons de l'utilisateur : tampon de relecture en SDRAM
set_source_files_properties(${APP}/audio/sons.c PROPERTIES
  COMPILE_DEFINITIONS "SONS_BIG=__attribute__((section(\".sdram\")))")
# Bande des effets (4 Mio) et lignes de la réverbération en SDRAM
set_source_files_properties(${APP}/audio/fx.c PROPERTIES COMPILE_DEFINITIONS FX_SDRAM)
# Tables des bips de mesure (poste et enceinte ensemble) en SDRAM
set_source_files_properties(${APP}/audio/bips.c PROPERTIES COMPILE_DEFINITIONS BIPS_SDRAM)
# Copies de travail de la télécommande (page du module) en SDRAM
set_source_files_properties(${APP}/bt/telctl.c PROPERTIES COMPILE_DEFINITIONS TELCTL_SDRAM)
target_link_libraries(radio_reveil PRIVATE faad fonts vendor)
target_compile_options(radio_reveil PRIVATE ${MCU_FLAGS} -ffunction-sections -fdata-sections
  -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
target_link_options(radio_reveil PRIVATE ${MCU_FLAGS}
  -T${CMAKE_CURRENT_SOURCE_DIR}/CM7/STM32H747XIHX_CM7.ld
  -Wl,--gc-sections -Wl,-Map=${CMAKE_BINARY_DIR}/radio_reveil.map -Wl,--print-memory-usage
  --specs=nano.specs -u _printf_float -Wl,--no-warn-rwx-segments)
target_link_libraries(radio_reveil PRIVATE ${MW}/ST/STM32_Audio/Addons/PDM/Lib/libPDMFilter_CM7_GCC_wc32.a m)

add_custom_command(TARGET radio_reveil POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:radio_reveil> ${CMAKE_BINARY_DIR}/radio_reveil.bin
  COMMAND ${CMAKE_SIZE} $<TARGET_FILE:radio_reveil>)

# --- Chargeur de démarrage : premier secteur de la flash, installe les mises à jour reçues sans fil
# (boot/boot.c). À programmer une fois par la sonde ; il n'est jamais réécrit ensuite.
add_executable(boot CM7/startup_stm32h747xx.s CM7/Core/Src/system_stm32h7xx.c boot/boot.c)
target_include_directories(boot PRIVATE ${APP}/bt)
target_link_libraries(boot PRIVATE vendor)
target_compile_options(boot PRIVATE ${MCU_FLAGS} -Os -ffunction-sections -fdata-sections
  -Wall -Wextra -Wno-unused-parameter $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
target_link_options(boot PRIVATE ${MCU_FLAGS}
  -T${CMAKE_CURRENT_SOURCE_DIR}/boot/boot.ld
  -Wl,--gc-sections -Wl,-Map=${CMAKE_BINARY_DIR}/boot.map -Wl,--print-memory-usage
  --specs=nano.specs --specs=nosys.specs -Wl,--no-warn-rwx-segments)
