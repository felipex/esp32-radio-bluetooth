/*
 * Where the audio comes from: implemented by source_radio.c (MP3 web radio).
 */
#pragma once

#include <stdint.h>

/* start receiving; Wi-Fi must be started right before */
void audio_source_start(void);

/* fill data with 16-bit stereo PCM at 44.1 kHz, or silence if there is none; never blocks.
 * Called from the Bluetooth BTC task. */
void audio_source_read(uint8_t *data, int32_t len);
