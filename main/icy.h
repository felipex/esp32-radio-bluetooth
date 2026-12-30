/* Song titles of web radios: every "metaint" bytes of audio, the server inserts a block of text (ICY metadata),
 * which must be removed before decoding. Does not depend on ESP-IDF. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ICY_TITLE_BYTES    (160)

typedef struct {
    uint32_t metaint;                   /* 0: the station sends no titles */
    uint32_t audio_left;                /* until the next block */
    uint32_t text_left;                 /* of the current block */
    size_t text_len;
    char text[ICY_TITLE_BYTES + 16];    /* start of the block, enough for the title */
    char title[ICY_TITLE_BYTES];        /* UTF-8, without control characters, quotation marks or backslashes */
} icy_t;

void icy_init(icy_t *icy, uint32_t metaint);

/* remove the text from data, in place, and return the length of the audio; *new_title tells if there is a title to
 * read, which may be empty */
size_t icy_filter(icy_t *icy, uint8_t *data, size_t len, bool *new_title);
