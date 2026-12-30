#include "check.h"
#include "mdns_answer.h"

#define A       1
#define TXT     16
#define AAAA    28
#define ANY     255
#define UNICAST 0x8000

static const uint8_t IP[4] = {10, 1, 2, 3};
static const uint8_t RECORD_A[] = "\x05radio\x05local\x00\x00\x01\x80\x01\x00\x00\x00\x78\x00\x04\x0a\x01\x02\x03";
static const uint8_t RECORD_NSEC[] = "\x05radio\x05local\x00\x00\x2f\x80\x01\x00\x00\x00\x78\x00\x10\x05radio\x05local\x00\x00\x01\x40";
static const uint8_t NAME[] = "\x05radio\x05local";    /* with the final zero */

static uint8_t s_query[300];
static size_t s_len;
static uint8_t s_answer[MDNS_MAX_ANSWER];
static bool s_unicast;

static void start_query(void)
{
    memset(s_query, 0, 12);
    s_query[1] = 7;    /* id */
    s_len = 12;
}

static void question(const void *name, size_t len, int type, int class)
{
    memcpy(s_query + s_len, name, len);
    s_len += len;
    s_query[s_len++] = type >> 8;
    s_query[s_len++] = type;
    s_query[s_len++] = class >> 8;
    s_query[s_len++] = class;
    s_query[5]++;
}

static size_t ask(const char *host, bool legacy)
{
    uint8_t *query = exact_copy(s_query, s_len);
    uint8_t *answer = malloc(MDNS_MAX_ANSWER);
    size_t n = mdns_answer(query, s_len, host, IP, legacy, answer, &s_unicast);

    CHECK(n <= MDNS_MAX_ANSWER);
    memcpy(s_answer, answer, n);
    free(query);
    free(answer);
    return n;
}

static size_t ask_one(const void *name, size_t len, int type, int class, bool legacy)
{
    start_query();
    question(name, len, type, class);
    return ask("radio", legacy);
}

#define ASK(name, type, class)    ask_one(name, sizeof(name), type, class, false)

static bool is_full_answer(size_t n)
{
    static const uint8_t header[12] = {0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 1};
    size_t a = sizeof(RECORD_A) - 1;
    size_t nsec = sizeof(RECORD_NSEC) - 1;
    return n == 12 + a + nsec && memcmp(s_answer, header, 12) == 0 && memcmp(s_answer + 12, RECORD_A, a) == 0 &&
           memcmp(s_answer + 12 + a, RECORD_NSEC, nsec) == 0;
}

int main(void)
{
    CHECK(is_full_answer(ASK(NAME, A, 1)) && !s_unicast);
    CHECK(is_full_answer(ASK("\x05RADIO\x05Local", ANY, 1 | UNICAST)) && s_unicast);

    /* there is no IPv6: say so, instead of keeping the phone waiting */
    size_t n = ASK(NAME, AAAA, 1);
    CHECK(n == 12 + sizeof(RECORD_NSEC) - 1 && memcmp(s_answer + 12, RECORD_NSEC, sizeof(RECORD_NSEC) - 1) == 0);

    /* two questions, the second with a compressed name, after one that is not for us */
    start_query();
    question("\x04_tcp\x05local", 12, ANY, 1);
    size_t name_at = s_len;
    question(NAME, sizeof(NAME), AAAA, 1);
    question((uint8_t[]){0xc0, name_at}, 2, A, 1);
    CHECK(is_full_answer(ask("radio", false)));

    /* a conventional DNS client gets its id and question back, and a short lifetime */
    n = ask_one(NAME, sizeof(NAME), A, 1, true);
    CHECK(n > 12 && s_unicast && s_answer[1] == 7 && s_answer[5] == 1 && s_answer[7] == 1);
    CHECK(memcmp(s_answer + 12, NAME, sizeof(NAME)) == 0);

    /* not for us */
    CHECK(ASK("\x04radi\x05local", A, 1) == 0);
    CHECK(ASK("\x05radio", A, 1) == 0);
    CHECK(ASK("\x05radio\x05local\x01x", A, 1) == 0);
    CHECK(ASK(NAME, TXT, 1) == 0);
    CHECK(ASK(NAME, A, 3) == 0);

    /* malformed: a name that points to itself, or outside the message; an answer; nothing */
    CHECK(ask_one((uint8_t[]){0xc0, 12}, 2, A, 1, false) == 0);
    CHECK(ask_one((uint8_t[]){0xff, 0xff}, 2, A, 1, false) == 0);
    ASK(NAME, A, 1);
    s_query[2] = 0x84;
    CHECK(ask("radio", false) == 0);
    s_len = 0;
    CHECK(ask("radio", false) == 0);

    /* the longest name accepted must fit in the answer */
    char host[34];
    uint8_t name[41];
    memset(host, 'a', sizeof(host));
    host[32] = '\0';
    name[0] = 32;
    memcpy(name + 1, host, 32);
    memcpy(name + 33, "\x05local", 7);
    start_query();
    question(name, 40, A, 1);
    CHECK(ask(host, true) > 0);
    host[32] = 'a';
    host[33] = '\0';
    CHECK(mdns_announcement(host, IP, s_answer) == 0);
    CHECK(mdns_announcement("radio", IP, s_answer) == 12 + sizeof(RECORD_A) - 1);

    srand(1);
    for (int i = 0; i < 200000; i++) {
        ASK(NAME, i % 2 ? A : AAAA, 1);
        for (int k = rand() % 4; k >= 0; k--) {
            s_query[rand() % s_len] = rand() % 3 ? rand() : 0xc0;
        }
        s_len = rand() % 3 ? s_len : rand() % (s_len + 1);
        ask("radio", i % 3 == 0);
    }
    return 0;
}
