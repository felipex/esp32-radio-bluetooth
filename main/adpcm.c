#include <string.h>
#include "adpcm.h"

#define STEP_INDEX_MAX    (88)

static const int8_t s_index_adjust[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static const int16_t s_step[STEP_INDEX_MAX + 1] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767,
};

bool adpcm_frame_is_valid(const uint8_t *frame)
{
    const uint8_t *side = frame + ADPCM_MID_BYTES;
    return frame[3] == ADPCM_MAGIC_MID && frame[2] <= STEP_INDEX_MAX &&
           side[3] == ADPCM_MAGIC_SIDE && side[2] <= STEP_INDEX_MAX;
}

static void decode_block(const uint8_t *block, int16_t *pcm, int samples)
{
    int predictor = (int16_t)(block[0] | (block[1] << 8));
    int index = block[2];

    for (int i = 0; i < samples; i++) {
        uint8_t byte = block[ADPCM_HEADER_BYTES + i / 2];
        int code = (i & 1) ? (byte & 0x0f) : (byte >> 4);
        int step = s_step[index];
        int diff = step >> 3;

        if (code & 4) {
            diff += step;
        }
        if (code & 2) {
            diff += step >> 1;
        }
        if (code & 1) {
            diff += step >> 2;
        }
        predictor += (code & 8) ? -diff : diff;
        if (predictor > INT16_MAX) {
            predictor = INT16_MAX;
        } else if (predictor < INT16_MIN) {
            predictor = INT16_MIN;
        }
        index += s_index_adjust[code & 7];
        if (index < 0) {
            index = 0;
        } else if (index > STEP_INDEX_MAX) {
            index = STEP_INDEX_MAX;
        }
        pcm[i] = (int16_t)predictor;
    }
}

static int16_t clip(int v)
{
    return v > INT16_MAX ? INT16_MAX : (v < INT16_MIN ? INT16_MIN : (int16_t)v);
}

void adpcm_decode_frame(const uint8_t *frame, int16_t *pcm)
{
    static int16_t s_mid[ADPCM_MID_SAMPLES];
    static int16_t s_side[7 + ADPCM_SIDE_SAMPLES];    /* starts with the last 7 samples of the previous frame */

    decode_block(frame, s_mid, ADPCM_MID_SAMPLES);
    memmove(s_side, s_side + ADPCM_SIDE_SAMPLES, 7 * sizeof(s_side[0]));
    decode_block(frame + ADPCM_MID_BYTES, s_side + 7, ADPCM_SIDE_SAMPLES);

    /* The missing side samples are interpolated from 8 neighbours. This delays side by 8 output samples,
     * which the sender compensates by delaying mid. */
    for (int k = 0; k < ADPCM_SIDE_SAMPLES; k++) {
        const int16_t *p = s_side + k;
        int even = p[3];
        int odd = (1225 * (p[3] + p[4]) - 245 * (p[2] + p[5]) + 49 * (p[1] + p[6]) - 5 * (p[0] + p[7]) + 1024) >> 11;

        pcm[4 * k]     = clip(s_mid[2 * k] + even);
        pcm[4 * k + 1] = clip(s_mid[2 * k] - even);
        pcm[4 * k + 2] = clip(s_mid[2 * k + 1] + odd);
        pcm[4 * k + 3] = clip(s_mid[2 * k + 1] - odd);
    }
}
