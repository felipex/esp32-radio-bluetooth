/* Control of the web radio (source_radio.c), used by the web page (web.c). */
#pragma once

#include <stdbool.h>

#define RADIO_URL_BYTES     (256)
#define RADIO_NAME_BYTES    (128)

typedef enum {
    RADIO_NO_SPEAKER,    /* the Bluetooth speaker is not playing */
    RADIO_CONNECTING,    /* opening the station or filling the buffer */
    RADIO_PLAYING,
    RADIO_FAILED,        /* see radio_error(); it keeps trying */
} radio_state_t;

/* the stations of stations.h, plus one chosen by address, if any */
int radio_station_count(void);
void radio_station_name(int station, char name[RADIO_NAME_BYTES]);
int radio_station(void);
radio_state_t radio_state(void);

/* why the current station does not play, for the user; empty if there is no error */
const char *radio_error(void);

/* returns false if there is no such station */
bool radio_select(int station);

/* play any http:// address, which becomes the last station; returns false if url or name is not acceptable */
bool radio_play_url(const char *url, const char *name);
