/* Plays the station chosen in station_list.h. */
#pragma once

#include <stdbool.h>

#define RADIO_TITLE_BYTES   (160)

/* Start receiving, as soon as the network and the speaker are ready. NVS must be initialized. Returns false if there is
 * not enough memory. */
bool radio_start(void);

typedef enum {
    RADIO_NO_SPEAKER,    /* the Bluetooth speaker is not playing */
    RADIO_CONNECTING,    /* opening the station or filling the buffer */
    RADIO_PLAYING,
    RADIO_FAILED,        /* see radio_error(); it keeps trying */
} radio_state_t;

typedef enum {
    RADIO_OK,
    RADIO_NO_ANSWER,
    RADIO_REFUSED,          /* the server answered with an error */
    RADIO_BAD_ADDRESS,
    RADIO_NEEDS_HTTPS,
    RADIO_NOT_SUPPORTED,    /* not MP3, or not at 44.1 kHz */
} radio_error_t;

radio_state_t radio_state(void);

/* the song, as sent by the station; empty if it is unknown. Safe to put in JSON. Returns for how many seconds it
 * has been playing, or -1 if it had already started when the station was opened. */
int radio_title(char title[RADIO_TITLE_BYTES]);

/* why the current station does not play */
radio_error_t radio_error(void);

/* Play another station, with sound even if it was muted: see station_list_select() and station_list_select_url(), which must not be called directly. */
bool radio_select(int station);
bool radio_play_url(const char *url, const char *name);
void radio_next(void);
