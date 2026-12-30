/* Control of the web radio (source_radio.c), used by the web page (web.c). */
#pragma once

#include <stdbool.h>

typedef enum {
    RADIO_NO_SPEAKER,    /* the Bluetooth speaker is not playing */
    RADIO_CONNECTING,    /* opening the station or filling the buffer */
    RADIO_PLAYING,
} radio_state_t;

int radio_station_count(void);
const char *radio_station_name(int station);
int radio_station(void);
radio_state_t radio_state(void);

/* returns false if there is no such station */
bool radio_select(int station);
