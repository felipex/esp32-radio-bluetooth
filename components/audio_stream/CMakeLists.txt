idf_component_register(SRCS "audio_stream.c" "mp3_stream.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_timer esp_system)
