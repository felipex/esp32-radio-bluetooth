/* Decode a continuous MP3 stream, which may start in the middle of a frame or lose data. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MP3_FRAME_SAMPLES    (1152)    /* per channel */
#define MP3_SAMPLE_RATE      (44100)

typedef enum {
    MP3_STREAM_OK,             /* one frame decoded */
    MP3_STREAM_NEED_DATA,      /* the source has no more data for now */
    MP3_STREAM_SKIPPED,        /* bad or incomplete frame, call again */
    MP3_STREAM_UNSUPPORTED,    /* valid MP3, but not at MP3_SAMPLE_RATE */
} mp3_stream_result_t;

/* get up to len bytes of MP3 without blocking; returns how many */
typedef size_t (*mp3_stream_pull_t)(uint8_t *data, size_t len);

/* returns false if there is not enough memory */
bool mp3_stream_init(void);

/* forget the current stream, before decoding another one */
void mp3_stream_reset(void);

/* pcm holds 2 * MP3_FRAME_SAMPLES; *samples is the number of stereo samples written */
mp3_stream_result_t mp3_stream_decode(mp3_stream_pull_t pull, int16_t *pcm, size_t *samples);
