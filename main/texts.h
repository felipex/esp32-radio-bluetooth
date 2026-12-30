/* Every text that the user reads, in Portuguese, except the page (index.html) and the stations (stations.h). */
#pragma once

#include <inttypes.h>
#include "bt_speaker.h"
#include "radio.h"

/* history of the connection, at /log */
#define TEXT_BOARD_STARTED      "placa ligada, motivo"
#define TEXT_BOARD_RESTARTED    "a placa se reiniciou: o Bluetooth tinha travado"
#define TEXT_LOG_LINE           "há %"PRIu32" min %02"PRIu32" s: %s%s%s\n"    /* minutes, seconds, event, code, repetitions */
#define TEXT_LOG_REPEATED       ", %"PRIu32" vezes"

/* name of the station of CONFIG_WEBRADIO_EXTRA_STATION_URL */
#define TEXT_EXTRA_STATION      "Rádio do menuconfig"

const char *speaker_event_text(bt_speaker_event_t event);

/* empty if there is no error; safe to put in JSON */
const char *radio_error_text(radio_error_t error);
