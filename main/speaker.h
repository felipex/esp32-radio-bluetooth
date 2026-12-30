/* Volume of the Bluetooth speaker (main.c), used by the web page (web.c). */
#pragma once

#include <stdbool.h>

/* 0 to 100, or -1 if the speaker is not connected or does not report it */
int speaker_volume(void);

/* returns false if the volume cannot be changed now; the speaker may round it to its own steps */
bool speaker_set_volume(int percent);
