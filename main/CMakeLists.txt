idf_component_register(SRCS "bt_events.c" "main.c" "speaker_events.c" "test_tone.c" "wifi.c" "local_name.c" "mdns_answer.c" "button.c" "radio.c" "station_list.c" "icy.c" "web.c"
                    PRIV_REQUIRES audio_stream bt_speaker nvs_flash esp_wifi esp_netif esp_event esp_timer esp_http_client esp_http_server esp_driver_gpio lwip
                    INCLUDE_DIRS ".")

# the page is embedded compressed: it is sent faster, and with fewer buffers
idf_build_get_property(python PYTHON)
set(page "${CMAKE_CURRENT_SOURCE_DIR}/index.html")
set(page_gz "${CMAKE_CURRENT_BINARY_DIR}/index.html.gz")
add_custom_command(OUTPUT "${page_gz}"
    COMMAND ${python} -c "import gzip,sys; open(sys.argv[2],'wb').write(gzip.compress(open(sys.argv[1],'rb').read(),9,mtime=0))" "${page}" "${page_gz}"
    DEPENDS "${page}" VERBATIM)
add_custom_target(page_gz DEPENDS "${page_gz}")
target_add_binary_data(${COMPONENT_LIB} "${page_gz}" BINARY DEPENDS page_gz)
