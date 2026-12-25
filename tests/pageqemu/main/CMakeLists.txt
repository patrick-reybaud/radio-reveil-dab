set(MODEM "${CMAKE_CURRENT_LIST_DIR}/../../../esp32/main")
# Le vrai serveur du module (update.c) et sa logique des sons (sonscat.c) ; le reste est dans banc.c
idf_component_register(
    SRCS "banc.c" "${MODEM}/update.c" "${MODEM}/sonscat.c" "${MODEM}/trial.c"
    INCLUDE_DIRS "${MODEM}" "../../../firmware/App/bt"
    REQUIRES esp_eth esp_netif esp_event esp_http_server app_update esp_app_format mbedtls nvs_flash esp_timer
    EMBED_TXTFILES "${MODEM}/page.html")
