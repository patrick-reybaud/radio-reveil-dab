set(MODEM "${CMAKE_CURRENT_LIST_DIR}/../../../esp32/main")
# Le vrai serveur du module (update.c), sa logique des sons (sonscat.c), ses traces (traces.c,
# jrncat.c) et son réglage de la mémoire (memoire.c) ; le reste est dans banc.c
idf_component_register(
    SRCS "banc.c" "${MODEM}/update.c" "${MODEM}/sonscat.c" "${MODEM}/trial.c" "${MODEM}/memoire.c" "${MODEM}/traces.c" "${MODEM}/jrncat.c"
    INCLUDE_DIRS "${MODEM}" "../../../firmware/App/bt"
    REQUIRES esp_eth esp_netif esp_event esp_http_server app_update esp_app_format mbedtls nvs_flash esp_timer
             esp_wifi esp_system
    EMBED_TXTFILES "${MODEM}/page.html")
# comme dans le module : traces.c note la cause d'un arrêt sur erreur avant le redémarrage
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
