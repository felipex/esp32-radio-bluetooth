#include <math.h>
#include "test_tone.h"

/* one period in 100 samples is 441 Hz at 44.1 kHz */
#define TEST_TONE_PERIOD_SAMPLES    (100)
#define TEST_TONE_AMPLITUDE         (2000)    /* out of 32767, kept low on purpose */

static int16_t s_test_tone[TEST_TONE_PERIOD_SAMPLES];

void test_tone_init(void)
{
    for (int i = 0; i < TEST_TONE_PERIOD_SAMPLES; i++) {
        s_test_tone[i] = (int16_t)(TEST_TONE_AMPLITUDE * sinf(2.0f * (float)M_PI * i / TEST_TONE_PERIOD_SAMPLES));
    }
}

void test_tone_read(uint8_t *data, int32_t len)
{
    static int s_tone_pos = 0;

    int16_t *p_buf = (int16_t *)data;
    for (int i = 0; i + 1 < (len >> 1); i += 2) {
        p_buf[i] = p_buf[i + 1] = s_test_tone[s_tone_pos];
        s_tone_pos = (s_tone_pos + 1) % TEST_TONE_PERIOD_SAMPLES;
    }
}
