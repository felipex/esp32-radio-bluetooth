set(srcs "bt_app_core.c" "main.c" "wifi.c")
if(CONFIG_EXAMPLE_AUDIO_SOURCE_RADIO)
    list(APPEND srcs "source_radio.c" "mp3_stream.c" "web.c")
    set(embed "index.html")
else()
    list(APPEND srcs "source_pc.c" "adpcm.c")
endif()

idf_component_register(SRCS ${srcs}
                    PRIV_REQUIRES bt nvs_flash esp_wifi esp_netif esp_event esp_timer esp_http_client esp_http_server esp_driver_gpio lwip
                    INCLUDE_DIRS "."
                    EMBED_TXTFILES ${embed})
