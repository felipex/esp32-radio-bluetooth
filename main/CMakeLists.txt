idf_component_register(SRCS "bt_app_core.c" "bt_events.c" "main.c" "wifi.c" "source_radio.c" "mp3_stream.c" "icy.c" "web.c"
                    PRIV_REQUIRES bt nvs_flash esp_wifi esp_netif esp_event esp_timer esp_http_client esp_http_server esp_driver_gpio lwip
                    INCLUDE_DIRS "."
                    EMBED_TXTFILES "index.html")
