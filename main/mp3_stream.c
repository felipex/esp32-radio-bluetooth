#include <string.h>
#include "mp3dec.h"
#include "mp3_stream.h"

/* the largest frame is 1441 bytes; the decoder also looks at the header of the next one */
#define INPUT_BYTES    (2048)

/* After a reset the first frames may refer to data of the previous stream (bit reservoir): play them muted. */
#define MUTED_FRAMES   (3)

static HMP3Decoder s_decoder;
static uint8_t s_input[INPUT_BYTES];
static size_t s_filled;
static int s_mute;

static void discard(size_t n)
{
    s_filled -= n;
    memmove(s_input, s_input + n, s_filled);
}

bool mp3_stream_init(void)
{
    s_decoder = MP3InitDecoder();
    s_filled = 0;
    return s_decoder != NULL;
}

void mp3_stream_reset(void)
{
    s_filled = 0;
    s_mute = MUTED_FRAMES;
}

mp3_stream_result_t mp3_stream_decode(mp3_stream_pull_t pull, int16_t *pcm, size_t *samples)
{
    *samples = 0;
    s_filled += pull(s_input + s_filled, INPUT_BYTES - s_filled);

    int start = MP3FindSyncWord(s_input, s_filled);
    if (start < 0) {
        /* keep the last byte: it may be the first half of a sync word */
        bool had_data = s_filled > 1;
        if (had_data) {
            discard(s_filled - 1);
        }
        return had_data ? MP3_STREAM_SKIPPED : MP3_STREAM_NEED_DATA;
    }
    discard(start);

    unsigned char *next = s_input;
    int left = s_filled;
    int err = MP3Decode(s_decoder, &next, &left, pcm, 0);

    if (err == ERR_MP3_INDATA_UNDERFLOW) {
        if (s_filled < INPUT_BYTES) {
            return MP3_STREAM_NEED_DATA;
        }
        discard(1);    /* no real frame is this long */
        return MP3_STREAM_SKIPPED;
    }
    if (err != ERR_MP3_NONE) {
        /* after a gap the decoder lacks data from earlier frames, but it does step over this one;
         * on other errors, look for the next sync word */
        size_t used = next - s_input;
        discard(err == ERR_MP3_MAINDATA_UNDERFLOW && used > 0 ? used : 1);
        return MP3_STREAM_SKIPPED;
    }
    discard(next - s_input);

    MP3FrameInfo info;
    MP3GetLastFrameInfo(s_decoder, &info);
    if (info.samprate != MP3_SAMPLE_RATE) {
        return MP3_STREAM_UNSUPPORTED;
    }
    *samples = info.outputSamps / info.nChans;
    if (info.nChans == 1) {
        for (int i = *samples - 1; i >= 0; i--) {
            pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
        }
    }
    if (s_mute > 0) {
        s_mute--;
        memset(pcm, 0, *samples * 2 * sizeof(int16_t));
    }
    return MP3_STREAM_OK;
}
