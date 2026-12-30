/*
 * Audio over Wi-Fi: receives ADPCM frames (44.1 kHz, stereo, see adpcm.h) on a TCP port.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* true when a Wi-Fi network is configured in menuconfig */
bool audio_net_is_configured(void);

/* connect to Wi-Fi and start the TCP audio server; NVS must be initialized */
void audio_net_start(void);

/* fill data with received audio as 16-bit stereo PCM, or silence if there is none; never blocks */
void audio_net_read(uint8_t *data, int32_t len);
