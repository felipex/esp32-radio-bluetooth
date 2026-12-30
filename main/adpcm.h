/*
 * Stereo audio as IMA ADPCM, 4 bits per sample, in self-contained frames (same layout as tools/send_audio.py).
 * To save bandwidth, a frame carries mid = (L+R)/2 at full rate and side = (L-R)/2 at half rate:
 * one mid block followed by one side block. Each block:
 *   bytes 0-1  predictor before the first sample (little endian)
 *   byte  2    step index before the first sample
 *   byte  3    ADPCM_MAGIC_MID or ADPCM_MAGIC_SIDE
 *   rest       samples, first one in the high nibble
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define ADPCM_HEADER_BYTES     (4)
#define ADPCM_MID_SAMPLES      (504)    /* 11.4 ms at 44.1 kHz */
#define ADPCM_SIDE_SAMPLES     (ADPCM_MID_SAMPLES / 2)
#define ADPCM_MID_BYTES        (ADPCM_HEADER_BYTES + ADPCM_MID_SAMPLES / 2)
#define ADPCM_SIDE_BYTES       (ADPCM_HEADER_BYTES + ADPCM_SIDE_SAMPLES / 2)
#define ADPCM_FRAME_BYTES      (ADPCM_MID_BYTES + ADPCM_SIDE_BYTES)    /* 386, or 33.8 kB/s */
#define ADPCM_FRAME_SAMPLES    (2 * ADPCM_MID_SAMPLES)
#define ADPCM_MAGIC_MID        (0xB1)
#define ADPCM_MAGIC_SIDE       (0xB2)

bool adpcm_frame_is_valid(const uint8_t *frame);

/* decode one valid frame into ADPCM_FRAME_SAMPLES interleaved left/right samples; not reentrant */
void adpcm_decode_frame(const uint8_t *frame, int16_t *pcm);
