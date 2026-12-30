#include "check.h"
#include "icy.h"

#define METAINT    16

/* METAINT bytes of audio, a text, and more audio, received in pieces of the given size */
static const char *title_of(const char *text, size_t text_len, size_t piece)
{
    static icy_t icy;
    uint8_t stream[2 * METAINT + 1 + 4080];
    uint8_t audio[2 * METAINT];
    size_t units = (text_len + 15) / 16;
    size_t len = 2 * METAINT + 1 + units * 16;
    size_t got = 0;
    int titles = 0;

    CHECK(units <= 255);
    memset(stream, 0, sizeof(stream));
    for (int i = 0; i < METAINT; i++) {
        stream[i] = i + 1;
        stream[METAINT + 1 + units * 16 + i] = METAINT + i + 1;
    }
    stream[METAINT] = units;
    memcpy(stream + METAINT + 1, text, text_len);

    icy_init(&icy, METAINT);
    for (size_t i = 0; i < len; i += piece) {
        size_t n = len - i < piece ? len - i : piece;
        uint8_t *part = exact_copy(stream + i, n);
        bool new_title;
        size_t out = icy_filter(&icy, part, n, &new_title);
        CHECK(out <= n && got + out <= sizeof(audio));
        memcpy(audio + got, part, out);
        got += out;
        titles += new_title;
        free(part);
    }
    /* the text must not reach the decoder, and no audio may be lost */
    CHECK(got == sizeof(audio));
    for (size_t i = 0; i < sizeof(audio); i++) {
        CHECK(audio[i] == i + 1);
    }
    return titles == 1 ? icy.title : NULL;
}

static void check_title(const char *text, const char *expected)
{
    for (size_t piece = 1; piece < 80; piece++) {
        const char *title = title_of(text, strlen(text), piece);
        CHECK((title == NULL) == (expected == NULL));
        CHECK(title == NULL || strcmp(title, expected) == 0);
    }
}

int main(void)
{
    check_title("StreamTitle='Gal Costa - Baby';StreamUrl='';", "Gal Costa - Baby");
    check_title("StreamTitle='Don't Stop';", "Don't Stop");
    check_title("StreamTitle='';", "");
    check_title("StreamUrl='x';", NULL);
    check_title("", NULL);
    check_title("StreamTitle='  a \t  b  ';", "a b");
    check_title("StreamTitle='say \"hi\" \\ bye';", "say 'hi' / bye");       /* must be safe in JSON */
    check_title("StreamTitle='Jo\xc3\xa3o';", "Jo\xc3\xa3o");
    check_title("StreamTitle='Jo\xe3o';", "Jo\xc3\xa3o");                    /* Latin-1 */
    check_title("StreamTitle='\xef\xbb\xbfOi';", "Oi");

    /* no titles in this station: everything is audio */
    icy_t icy;
    uint8_t data[] = {1, 2, 3};
    bool new_title;
    icy_init(&icy, 0);
    CHECK(icy_filter(&icy, data, sizeof(data), &new_title) == 3 && !new_title);

    /* too long: cut, but never in the middle of a character */
    char text[400] = "StreamTitle='x";
    for (int i = 0; i < 150; i++) {
        strcat(text, "\xc3\xa3");
    }
    const char *title = title_of(text, strlen(text), 64);
    size_t len = strlen(title);
    CHECK(len > 100 && len < ICY_TITLE_BYTES && len % 2 == 1);

    srand(1);
    for (int i = 0; i < 50000; i++) {
        size_t n = 13 + rand() % 300;
        memcpy(text, "StreamTitle='", 13);
        for (size_t k = 13; k < n; k++) {
            text[k] = rand();
        }
        title = title_of(text, n, 1 + rand() % 100);
        for (const char *c = title; c != NULL && *c != '\0'; c++) {
            CHECK((unsigned char)*c >= ' ' && *c != '"' && *c != '\\' && *c != 0x7f);
        }
    }
    return 0;
}
