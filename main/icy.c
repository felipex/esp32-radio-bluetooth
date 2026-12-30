#include <string.h>
#include "icy.h"

#define TITLE_KEY    "StreamTitle='"

void icy_init(icy_t *icy, uint32_t metaint)
{
    memset(icy, 0, sizeof(*icy));
    icy->metaint = metaint;
    icy->audio_left = metaint;
}

/* length of the UTF-8 character at s, 0 if it is not valid, or -1 if the text ends in the middle of it */
static int utf8_char(const uint8_t *s, size_t len)
{
    int n = s[0] < 0x80 ? 1 : (s[0] >= 0xc2 && s[0] < 0xe0) ? 2 : (s[0] & 0xf0) == 0xe0 ? 3 : (s[0] >= 0xf0 && s[0] < 0xf5) ? 4 : 0;

    for (int i = 1; i < n; i++) {
        if (i >= len) {
            return -1;
        }
        if ((s[i] & 0xc0) != 0x80) {
            return 0;
        }
    }
    return n;
}

static bool is_utf8(const uint8_t *s, size_t len)
{
    for (size_t i = 0; i < len;) {
        int n = utf8_char(s + i, len - i);
        if (n <= 0) {
            return n < 0;
        }
        i += n;
    }
    return true;
}

static void set_title(icy_t *icy, const uint8_t *s, size_t len)
{
    bool utf8 = is_utf8(s, len);
    char *title = icy->title;
    size_t out = 0;

    for (size_t i = 0; i < len;) {
        char c[4];
        int in = 1;
        int n = 1;

        if (s[i] == '"' || s[i] == '\\') {
            c[0] = s[i] == '"' ? '\'' : '/';
        } else if (s[i] < ' ' || s[i] == 0x7f) {
            c[0] = ' ';
        } else if (s[i] < 0x80) {
            c[0] = s[i];
        } else if (utf8) {
            in = n = utf8_char(s + i, len - i);
            if (n < 0) {
                break;
            }
            memcpy(c, s + i, n);
            if (n == 3 && memcmp(c, "\xef\xbb\xbf", 3) == 0) {
                n = 0;    /* byte order mark, sent by some stations */
            }
        } else {    /* Latin-1 */
            c[0] = 0xc0 | (s[i] >> 6);
            c[1] = 0x80 | (s[i] & 0x3f);
            n = 2;
        }
        i += in;
        if (n == 1 && c[0] == ' ' && (out == 0 || title[out - 1] == ' ')) {
            continue;
        }
        if (out + n >= ICY_TITLE_BYTES) {
            break;
        }
        memcpy(title + out, c, n);
        out += n;
    }
    while (out > 0 && title[out - 1] == ' ') {
        out--;
    }
    title[out] = '\0';
}

/* returns true if the block has a title */
static bool parse(icy_t *icy)
{
    icy->text[icy->text_len] = '\0';
    char *start = strstr(icy->text, TITLE_KEY);
    if (start == NULL) {
        return false;
    }
    start += strlen(TITLE_KEY);
    /* the title itself may have apostrophes */
    char *end = strstr(start, "';");
    set_title(icy, (uint8_t *)start, end != NULL ? end - start : strlen(start));
    return true;
}

size_t icy_filter(icy_t *icy, uint8_t *data, size_t len, bool *new_title)
{
    size_t out = 0;

    *new_title = false;
    if (icy->metaint == 0) {
        return len;
    }
    for (size_t i = 0; i < len;) {
        size_t n = len - i;
        if (icy->text_left > 0) {
            if (n > icy->text_left) {
                n = icy->text_left;
            }
            size_t space = sizeof(icy->text) - 1 - icy->text_len;
            size_t copy = n < space ? n : space;
            memcpy(icy->text + icy->text_len, data + i, copy);
            icy->text_len += copy;
            icy->text_left -= n;
            if (icy->text_left == 0 && parse(icy)) {
                *new_title = true;
            }
        } else if (icy->audio_left > 0) {
            if (n > icy->audio_left) {
                n = icy->audio_left;
            }
            memmove(data + out, data + i, n);
            out += n;
            icy->audio_left -= n;
        } else {
            n = 1;    /* the length of the text, in units of 16 bytes */
            icy->text_left = data[i] * 16;
            icy->text_len = 0;
            icy->audio_left = icy->metaint;
        }
        i += n;
    }
    return out;
}
