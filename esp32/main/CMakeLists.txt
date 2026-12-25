idf_component_register(
    SRCS "main.c" "link.c" "bt.c" "avdtp_garde.c" "audio.c" "update.c" "trial.c" "board.c"
         "net.c" "wifi.c" "wcfg.c" "sonscat.c" "replay.c" "rpapi.c" "wradio.c" "m4a.c" "chan.c" "majnet.c" "majfiche.c"
    # btlink_proto.h et fw_stage.h sont communs avec le micrologiciel du STM32
    INCLUDE_DIRS "." "../../firmware/App/bt"
    REQUIRES esp_driver_spi esp_driver_gpio bt btstack nvs_flash esp_app_format
             esp_wifi esp_netif esp_event esp_http_server app_update
             esp_http_client mbedtls json esp_psram esp_coex esp_timer
    EMBED_TXTFILES "page.html" "maj_cle.pem"
)

# avdtp_garde.c se place devant deux fonctions de BTstack (l'accepteur AVDTP) : l'éditeur de liens
# lui envoie les appels qui leur étaient destinés. Voir ce fichier.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=avdtp_acceptor_stream_config_subsm"
    "-Wl,--wrap=avdtp_acceptor_stream_config_subsm_run")
