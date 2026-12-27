set(MODEM "${CMAKE_CURRENT_LIST_DIR}/../../../esp32/main")
# Le vrai serveur du module (update.c), sa logique des sons (sonscat.c), ses traces (traces.c,
# jrncat.c) et son réglage de la mémoire (memoire.c) ; le reste est dans banc.c
idf_component_register(
    SRCS "banc.c" "${MODEM}/update.c" "${MODEM}/https.c" "${MODEM}/synchro.c" "${MODEM}/tele.c" "${MODEM}/sonscat.c" "${MODEM}/trial.c" "${MODEM}/memoire.c" "${MODEM}/traces.c" "${MODEM}/jrncat.c"
         "${MODEM}/bug.c" "${MODEM}/bugcat.c"
    INCLUDE_DIRS "${MODEM}" "../../../firmware/App/bt"
    REQUIRES esp_eth esp_netif esp_event esp_http_server app_update esp_app_format mbedtls nvs_flash esp_timer
             esp_wifi esp_system esp_psram spi_flash esp_http_client esp-tls
    EMBED_TXTFILES "${MODEM}/page.html")
# comme dans le module : traces.c note la cause d'un arrêt sur erreur avant le redémarrage
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
# Le vrai envoi d'un ticket (bug.c, bugcat.c), vers le faux GitHub que lancer.sh tient sur le Mac :
# vu de QEMU, le Mac est à l'adresse 10.0.2.2. (github_vrai.sh construit sans cela : face au vrai GitHub.)
if(NOT BUG_VRAI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE "BUG_API=\"http://10.0.2.2:8077/repos/essai/poste\"")
endif()
