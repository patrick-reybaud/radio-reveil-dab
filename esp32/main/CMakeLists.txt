idf_component_register(
    SRCS "main.c" "link.c" "bt.c" "avdtp_garde.c" "audio.c" "update.c" "https.c" "synchro.c" "micro.c" "ecoute.c" "tele.c" "trial.c" "board.c"
         "net.c" "wifi.c" "wcfg.c" "sonscat.c" "memoire.c" "traces.c" "jrncat.c" "replay.c" "rpapi.c" "wradio.c" "m4a.c" "chan.c" "majnet.c" "majfiche.c" "bug.c" "bugcat.c"
    # btlink_proto.h, btlink_flux.h et fw_stage.h sont communs avec le micrologiciel du STM32
    INCLUDE_DIRS "." "../../firmware/App/bt"
    REQUIRES esp_driver_spi esp_driver_gpio esp_driver_i2s bt btstack nvs_flash esp_app_format
             esp_wifi esp_netif esp_event esp_http_server app_update
             esp_http_client mbedtls json esp_psram esp_coex esp_timer esp_system spi_flash
    EMBED_TXTFILES "page.html" "maj_cle.pem"
)

# avdtp_garde.c se place devant deux fonctions de BTstack (l'accepteur AVDTP) : l'éditeur de liens
# lui envoie les appels qui leur étaient destinés. Voir ce fichier.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=avdtp_acceptor_stream_config_subsm"
    "-Wl,--wrap=avdtp_acceptor_stream_config_subsm_run")

# traces.c se place de même devant le gestionnaire d'arrêt sur erreur d'ESP-IDF, pour noter la cause
# et la pile d'appels avant le redémarrage : elles sont écrites dans le journal au démarrage suivant.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
