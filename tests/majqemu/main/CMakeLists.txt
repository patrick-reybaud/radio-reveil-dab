set(MODEM "${CMAKE_CURRENT_LIST_DIR}/../../../esp32/main")
idf_component_register(
    SRCS "banc.c" "${MODEM}/majnet.c" "${MODEM}/majfiche.c" "${MODEM}/update.c" "${MODEM}/https.c" "${MODEM}/synchro.c" "${MODEM}/tele.c" "${MODEM}/sonscat.c" "${MODEM}/trial.c"
         "${MODEM}/memoire.c" "${MODEM}/traces.c" "${MODEM}/jrncat.c" "${MODEM}/bug.c" "${MODEM}/bugcat.c"
    INCLUDE_DIRS "${MODEM}" "../../../firmware/App/bt"
    REQUIRES esp_eth esp_netif esp_event esp_http_server esp_http_client app_update esp_app_format mbedtls nvs_flash esp_timer
             esp_wifi esp_system esp_psram spi_flash
    EMBED_TXTFILES "${MODEM}/page.html" "${MODEM}/maj_cle.pem")
# Version d'essai (prerelease), que « latest » ne montre pas : MAJ_TAG=v0.9.0 idf.py build
if(NOT "$ENV{MAJ_TAG}" STREQUAL "")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "MAJ_FICHE_URL=MAJ_BASE \"download/$ENV{MAJ_TAG}/maj.txt\"")
endif()
# comme dans le module : traces.c se place devant le gestionnaire d'arrêt sur erreur d'ESP-IDF
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
