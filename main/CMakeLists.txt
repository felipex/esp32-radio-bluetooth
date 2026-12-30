idf_component_register(SRCS "bt_app_core.c"
                            "audio_net.c"
                            "adpcm.c"
                            "main.c"
                    PRIV_REQUIRES bt nvs_flash esp_wifi esp_netif esp_event lwip
                    INCLUDE_DIRS ".")
