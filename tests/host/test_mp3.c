/* Uses silent frames made here, so it checks how the stream is followed, not the quality of the sound. */
#include "check.h"
#include "mp3_stream.h"

#define FRAME_44K    417    /* 128 kbps at 44.1 kHz, without padding */
#define FRAME_48K    384

static uint8_t s_data[100 * FRAME_44K];
static size_t s_len;
static size_t s_pos;
static size_t s_piece;

static size_t pull(uint8_t *data, size_t len)
{
    size_t n = s_len - s_pos;
    n = n < len ? n : len;
    n = n < s_piece ? n : s_piece;
    memcpy(data, s_data + s_pos, n);
    s_pos += n;
    return n;
}

static void add_frame(size_t len, uint8_t rate, uint8_t mode)
{
    CHECK(s_len + len <= sizeof(s_data));
    memset(s_data + s_len, 0, len);
    memcpy(s_data + s_len, (uint8_t[]){0xff, 0xfb, 0x90 | rate, mode}, 4);
    s_len += len;
}

/* decode everything; returns the number of frames with the given result */
static int run(mp3_stream_result_t wanted, size_t piece)
{
    int count = 0;
    int idle = 0;
    s_pos = 0;
    s_piece = piece;
    mp3_stream_reset();
    for (int i = 0; idle < 3; i++) {
        int16_t *pcm = malloc(2 * MP3_FRAME_SAMPLES * sizeof(int16_t));
        size_t samples;
        mp3_stream_result_t result = mp3_stream_decode(pull, pcm, &samples);
        CHECK(result != MP3_STREAM_OK || samples == MP3_FRAME_SAMPLES);
        CHECK(result == MP3_STREAM_OK || samples == 0);
        CHECK(i < 1000000);    /* it must always make progress */
        count += result == wanted;
        idle = s_pos == s_len && result == MP3_STREAM_NEED_DATA ? idle + 1 : 0;
        free(pcm);
    }
    return count;
}

int main(void)
{
    CHECK(mp3_stream_init());

    for (int i = 0; i < 20; i++) {
        add_frame(FRAME_44K, 0, 0);
    }
    CHECK(run(MP3_STREAM_OK, 4096) >= 19);
    CHECK(run(MP3_STREAM_OK, 100) >= 19);

    /* the station is opened in the middle of a frame */
    memmove(s_data, s_data + 200, s_len -= 200);
    CHECK(run(MP3_STREAM_OK, 1000) >= 18);

    s_len = 0;
    for (int i = 0; i < 10; i++) {
        add_frame(FRAME_44K, 0, 0xc0);    /* mono: must come out as stereo */
    }
    CHECK(run(MP3_STREAM_OK, 1000) >= 9);

    s_len = 0;
    for (int i = 0; i < 10; i++) {
        add_frame(FRAME_48K, 4, 0);
    }
    CHECK(run(MP3_STREAM_OK, 1000) == 0 && run(MP3_STREAM_UNSUPPORTED, 1000) >= 9);

    srand(1);
    for (int i = 0; i < 300; i++) {
        s_len = 0;
        for (int k = 0; k < 20; k++) {
            add_frame(FRAME_44K, 0, 0);
        }
        /* few errors, or only noise */
        for (int k = i % 3 ? rand() % 50 : 20000; k > 0; k--) {
            s_data[rand() % s_len] = rand();
        }
        run(MP3_STREAM_OK, 1 + rand() % 2000);
    }
    return 0;
}
