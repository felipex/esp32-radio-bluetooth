/* 441 Hz, to check the speaker without the network. */
#pragma once

#include <stdint.h>

void test_tone_init(void);

/* fill data with 16-bit stereo PCM at 44.1 kHz */
void test_tone_read(uint8_t *data, int32_t len);
