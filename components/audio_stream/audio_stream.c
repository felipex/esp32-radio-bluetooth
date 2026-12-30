#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "audio_stream.h"
#include "mp3_stream.h"

#define BUFFER_BYTES         (18 * 1024)    /* with the ~11 KB that wait in the TCP window, ~1.8 s at 128 kbps */
#define PREBUFFER_BYTES      (15 * 1024)    /* collected before playback (re)starts */
#define PLAYER_IDLE_MS       (2000)         /* no reads for this long: the speaker is not playing */
#define MAX_TRIES            (8)            /* decode attempts per frame, to bound the time spent by the reader */

/* Muted if equal to MUTED. Kept when the board restarts by itself to recover the Bluetooth connection, so that the
 * sound does not come back unexpectedly. */
#define MUTED                (0x4d554445)
static RTC_NOINIT_ATTR volatile uint32_t s_mute;

_Static_assert(AUDIO_STREAM_RATE == MP3_SAMPLE_RATE, "the header must tell the rate of the decoder");

static StreamBufferHandle_t s_buffer;
static volatile bool s_flush;               /* set by the writer, cleared by the reader once the buffer is empty */
static volatile TickType_t s_last_read;
static volatile bool s_has_read;
static volatile bool s_playing;
static volatile uint32_t s_underruns;
static volatile uint32_t s_skipped;
static volatile uint32_t s_unsupported;     /* in a row */
static volatile bool s_decoded;             /* something was played since audio_stream_begin() */
static volatile uint32_t s_decode_max_us;
static volatile uint32_t s_stack_left;

static size_t pull(uint8_t *data, size_t len)
{
    return xStreamBufferReceive(s_buffer, data, len, 0);
}

/* returns the number of stereo samples decoded, 0 if there is nothing to play now */
static size_t next_frame(int16_t *pcm)
{
    size_t samples;

    if (s_flush) {
        while (pull((uint8_t *)pcm, 2 * MP3_FRAME_SAMPLES * sizeof(int16_t)) > 0) {
        }
        mp3_stream_reset();
        s_playing = false;
        s_flush = false;
    }
    if (!s_playing) {
        if (xStreamBufferBytesAvailable(s_buffer) < PREBUFFER_BYTES) {
            return 0;
        }
        s_playing = true;
    }
    for (int i = 0; i < MAX_TRIES; i++) {
        int64_t start = esp_timer_get_time();
        mp3_stream_result_t result = mp3_stream_decode(pull, pcm, &samples);
        uint32_t took = esp_timer_get_time() - start;
        if (took > s_decode_max_us) {
            s_decode_max_us = took;
        }

        switch (result) {
        case MP3_STREAM_OK:
            s_unsupported = 0;
            s_decoded = true;
            return samples;
        case MP3_STREAM_NEED_DATA:
            s_playing = false;
            s_underruns++;
            return 0;
        case MP3_STREAM_UNSUPPORTED:
            s_unsupported++;
            return 0;
        case MP3_STREAM_SKIPPED:
            s_skipped++;
            break;
        }
    }
    return 0;
}

bool audio_stream_muted(void)
{
    return s_mute == MUTED;
}

void audio_stream_mute(bool mute)
{
    s_mute = mute ? MUTED : 0;
}

void audio_stream_read(uint8_t *data, int32_t len)
{
    static int16_t s_pcm[2 * MP3_FRAME_SAMPLES];
    static size_t s_pcm_pos = 0;     /* bytes */
    static size_t s_pcm_len = 0;

    uint8_t *start = data;
    int32_t total = len;

    s_last_read = xTaskGetTickCount();
    s_has_read = true;
    while (len > 0) {
        if (s_pcm_pos == s_pcm_len) {
            s_pcm_pos = 0;
            s_pcm_len = s_buffer != NULL ? next_frame(s_pcm) * 2 * sizeof(int16_t) : 0;
            if (s_pcm_len == 0) {
                memset(data, 0, len);
                break;
            }
        }
        size_t n = s_pcm_len - s_pcm_pos;
        if (n > len) {
            n = len;
        }
        memcpy(data, (uint8_t *)s_pcm + s_pcm_pos, n);
        s_pcm_pos += n;
        data += n;
        len -= n;
    }
    if (audio_stream_muted()) {
        memset(start, 0, total);
    }
    s_stack_left = uxTaskGetStackHighWaterMark(NULL);
}

bool audio_stream_active(void)
{
    /* read before the clock: the reader updates it at any moment, and a time in the future would look very old */
    TickType_t last_read = s_last_read;
    return s_has_read && xTaskGetTickCount() - last_read < pdMS_TO_TICKS(PLAYER_IDLE_MS);
}

bool audio_stream_init(void)
{
    if (esp_reset_reason() == ESP_RST_POWERON) {
        s_mute = 0;
    }
    /* the buffer is created last: audio_stream_read() plays silence until it exists */
    return mp3_stream_init() && (s_buffer = xStreamBufferCreate(BUFFER_BYTES, 1)) != NULL;
}

void audio_stream_flush(void)
{
    s_flush = true;
}

bool audio_stream_flushing(void)
{
    return s_flush;
}

void audio_stream_begin(void)
{
    s_unsupported = 0;
    s_decoded = false;
}

size_t audio_stream_space(void)
{
    return xStreamBufferSpacesAvailable(s_buffer);
}

void audio_stream_write(const uint8_t *data, size_t len)
{
    xStreamBufferSend(s_buffer, data, len, 0);
}

bool audio_stream_playing(void)
{
    return s_playing && !s_flush && s_decoded;
}

bool audio_stream_decoded(void)
{
    return s_decoded;
}

uint32_t audio_stream_unsupported(void)
{
    return s_unsupported;
}

void audio_stream_get_stats(audio_stream_stats_t *stats)
{
    stats->buffer_percent = xStreamBufferBytesAvailable(s_buffer) * 100 / BUFFER_BYTES;
    stats->underruns = s_underruns;
    stats->skipped = s_skipped;
    stats->decode_max_us = s_decode_max_us;
    stats->stack_left = s_stack_left;
}
