/* Stations, in the order of the button. The page shows the text in parentheses as a description.
 * Addresses must be http://, MP3 and 44.1 kHz. */
#pragma once

typedef struct {
    const char *name;
    const char *url;
} station_t;

#define SOMAFM(id)    "http://ice1.somafm.com/" id "-128-mp3"

static const station_t s_stations[] = {
    {"Groove Salad (ambiente, downtempo)", SOMAFM("groovesalad")},
    {"Bossa Beyond (bossa nova)",          SOMAFM("bossa")},
    {"Reggae",                             SOMAFM("reggae")},
    {"Left Coast 70s (rock anos 70)",      SOMAFM("seventies")},
    {"Underground 80s (synthpop)",         SOMAFM("u80s")},
    {"Seven Inch Soul",                    SOMAFM("7soul")},
    {"Indie Pop Rocks",                    SOMAFM("indiepop")},
    {"Metal Detector",                     SOMAFM("metal")},
    {"Sonic Universe (jazz)",              SOMAFM("sonicuniverse")},
    {"Lush (vocal, eletrônica)",           SOMAFM("lush")},
    {"Drone Zone (ambiente espacial)",     SOMAFM("dronezone")},
    {"Boot Liquor (country)",              SOMAFM("bootliquor")},
    /* last, and only if set in menuconfig */
    {"Rádio do menuconfig",                CONFIG_EXAMPLE_RADIO_URL},
};
