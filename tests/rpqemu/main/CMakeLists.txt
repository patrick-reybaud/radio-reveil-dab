set(MODEM "${CMAKE_CURRENT_LIST_DIR}/../../../esp32/main")
set(RADIO "${CMAKE_CURRENT_LIST_DIR}/../../../firmware/App")
# Le vrai code du module (replay.c, rpapi.c, m4a.c, chan.c), et de la radio ce qui reçoit les
# canaux de données (rpchan.c)
idf_component_register(
    SRCS "banc.c" "${MODEM}/replay.c" "${MODEM}/rpapi.c" "${MODEM}/wradio.c" "${MODEM}/m4a.c" "${MODEM}/chan.c" "${RADIO}/replay/rpchan.c"
    INCLUDE_DIRS "${MODEM}" "${RADIO}/bt" "${RADIO}/replay"
    REQUIRES esp_eth esp_netif esp_event esp_http_client esp-tls mbedtls nvs_flash esp_timer json)
# Clé de l'Open API et heure du jour : données par lancer.sh, jamais écrites dans le dépôt
target_compile_definitions(${COMPONENT_LIB} PRIVATE "RF_KEY=\"$ENV{RF_KEY}\"" "BANC_NOW=$ENV{BANC_NOW}")
