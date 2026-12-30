/* Control of the web radio (source_radio.c), used by the web page (web.c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RADIO_URL_BYTES     (256)
#define RADIO_NAME_BYTES    (128)
#define RADIO_TITLE_BYTES   (160)
#define RADIO_MAX_FAVORITES (10)

typedef enum {
    RADIO_NO_SPEAKER,    /* the Bluetooth speaker is not playing */
    RADIO_CONNECTING,    /* opening the station or filling the buffer */
    RADIO_PLAYING,
    RADIO_FAILED,        /* see radio_error(); it keeps trying */
} radio_state_t;

/* Stations are numbered in this order: those of stations.h, the favorites, and the last one chosen by
 * address, if it is not a favorite. */
int radio_station_count(void);
int radio_builtin_count(void);
int radio_favorite_count(void);

/* changes whenever the numbering does */
uint32_t radio_list_version(void);

void radio_station_name(int station, char name[RADIO_NAME_BYTES]);
int radio_station(void);
radio_state_t radio_state(void);

/* the song, as sent by the station; empty if it is unknown. Safe to put in JSON. Returns for how many seconds it
 * has been playing, or -1 if it had already started when the station was opened. */
int radio_title(char title[RADIO_TITLE_BYTES]);

/* address of the current station */
void radio_url(char url[RADIO_URL_BYTES]);

/* why the current station does not play, for the user; empty if there is no error */
const char *radio_error(void);

/* The station goes on without sound. Choosing another one brings the sound back. */
void radio_mute(bool mute);
bool radio_muted(void);

/* returns false if there is no such station */
bool radio_select(int station);

/* Turn the station chosen by address into a favorite, or remove a favorite. The music goes on in both cases.
 * They fail if the list is not at the given version, since the number could then mean another station. */
bool radio_favorite_add(int station, uint32_t list_version);
bool radio_favorite_remove(int station, uint32_t list_version);

/* play any http:// address, which becomes the last station unless it is already in the list; returns false if url or name is not acceptable */
bool radio_play_url(const char *url, const char *name);
