/* From MP3 received at any pace to PCM at the pace of the player.
 *
 * One task writes MP3 and another one reads PCM; each function says which. MP3 is decoded in the task that reads, one
 * frame at a time, which avoids a second (PCM) buffer. Knows nothing about where the MP3 comes from. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_STREAM_RATE    (44100)

typedef struct {
    unsigned buffer_percent;
    uint32_t underruns;        /* times the buffer became empty */
    uint32_t skipped;          /* damaged MP3 frames */
    uint32_t decode_max_us;
    uint32_t stack_left;       /* of the task that reads, in bytes */
} audio_stream_stats_t;

/* returns false if there is not enough memory */
bool audio_stream_init(void);

/* Reader: fill data with 16-bit stereo PCM at AUDIO_STREAM_RATE, or silence if there is none. Never blocks, and may be
 * called before audio_stream_init(). */
void audio_stream_read(uint8_t *data, int32_t len);

/* whether audio_stream_read() is being called */
bool audio_stream_active(void);

/* Writer: throw away what was not played yet. The reader does it, so audio_stream_flushing() is true until its next
 * call; nothing may be written meanwhile, unless audio_stream_active() is false. */
void audio_stream_flush(void);
bool audio_stream_flushing(void);

/* Writer: a new stream starts, so audio_stream_decoded() and audio_stream_unsupported() start again */
void audio_stream_begin(void);

/* Writer: space is in bytes; what does not fit is discarded */
size_t audio_stream_space(void);
void audio_stream_write(const uint8_t *data, size_t len);

/* the stream is being heard, not just received */
bool audio_stream_playing(void);

/* something was decoded since audio_stream_begin() */
bool audio_stream_decoded(void);

/* number of frames, in a row, that are not at AUDIO_STREAM_RATE */
uint32_t audio_stream_unsupported(void);

/* The stream goes on without sound. Remains after a restart, except when the board is turned on, so that the sound does
 * not come back unexpectedly. */
void audio_stream_mute(bool mute);
bool audio_stream_muted(void);

void audio_stream_get_stats(audio_stream_stats_t *stats);
