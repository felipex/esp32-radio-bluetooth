#include <string.h>
#include <strings.h>
#include "mdns_answer.h"

#define HEADER_BYTES     (12)
#define TYPE_A           (1)
#define TYPE_AAAA        (28)
#define TYPE_NSEC        (47)
#define TYPE_ANY         (255)
#define CLASS_IN         (1)
#define TOP_BIT          (0x8000)    /* of the class: "answer by unicast" in a query, "replace the cache" in an answer */
#define TTL_SECONDS      (120)
#define LEGACY_TTL       (10)
#define MAX_POINTERS     (8)

static uint16_t get16(const uint8_t *p)
{
    return p[0] << 8 | p[1];
}

static uint8_t *put16(uint8_t *p, uint16_t v)
{
    p[0] = v >> 8;
    p[1] = v;
    return p + 2;
}

/* compare the name at *pos with <host>.local and move *pos past it; returns false if the message is malformed */
static bool read_name(const uint8_t *msg, size_t len, size_t *pos, const char *host, bool *is_host)
{
    const char *labels[] = {host, "local"};
    size_t i = *pos;
    int label = 0;
    int pointers = 0;

    *is_host = true;
    for (;;) {
        if (i >= len) {
            return false;
        }
        uint8_t n = msg[i];
        if ((n & 0xc0) == 0xc0) {
            if (i + 1 >= len || ++pointers > MAX_POINTERS) {
                return false;
            }
            if (pointers == 1) {
                *pos = i + 2;
            }
            i = get16(msg + i) & 0x3fff;
            continue;
        }
        if (n > 63 || i + 1 + n > len) {
            return false;
        }
        i++;
        if (n == 0) {
            break;
        }
        if (label >= 2 || strlen(labels[label]) != n || strncasecmp(labels[label], (const char *)msg + i, n) != 0) {
            *is_host = false;
        }
        label++;
        i += n;
    }
    if (pointers == 0) {
        *pos = i;
    }
    if (label != 2) {
        *is_host = false;
    }
    return true;
}

static uint8_t *put_name(uint8_t *p, const char *host)
{
    size_t n = strlen(host);

    *p++ = n;
    memcpy(p, host, n);
    memcpy(p + n, "\x05local", 7);
    return p + n + 7;
}

static uint8_t *put_record(uint8_t *p, const char *host, uint16_t type, bool legacy, const uint8_t *data, size_t len)
{
    p = put_name(p, host);
    p = put16(p, type);
    p = put16(p, legacy ? CLASS_IN : CLASS_IN | TOP_BIT);
    p = put16(p, 0);
    p = put16(p, legacy ? LEGACY_TTL : TTL_SECONDS);
    p = put16(p, len);
    memcpy(p, data, len);
    return p + len;
}

/* "this name has only an IPv4 address": otherwise phones wait for an IPv6 answer that never comes */
static uint8_t *put_only_ipv4(uint8_t *p, const char *host, bool legacy)
{
    uint8_t data[80];
    uint8_t *end = put_name(data, host);

    *end++ = 0;       /* types 0 to 255 */
    *end++ = 1;       /* bytes of the bit map */
    *end++ = 0x40;    /* type 1, A */
    return put_record(p, host, TYPE_NSEC, legacy, data, end - data);
}

static uint8_t *put_header(uint8_t *p, uint16_t id, int questions, int answers, int additional)
{
    p = put16(p, id);
    p = put16(p, 0x8400);    /* authoritative answer */
    p = put16(p, questions);
    p = put16(p, answers);
    p = put16(p, 0);
    return put16(p, additional);
}

static bool valid_host(const char *host)
{
    size_t n = strlen(host);
    return n > 0 && n <= 32;    /* three copies of it fit in MDNS_MAX_ANSWER */
}

size_t mdns_answer(const uint8_t *query, size_t len, const char *host, const uint8_t ip[4], bool legacy,
                   uint8_t answer[MDNS_MAX_ANSWER], bool *unicast)
{
    size_t pos = HEADER_BYTES;
    bool ipv4 = false;
    bool ipv6 = false;
    uint16_t first_type = 0;

    if (len < HEADER_BYTES || (query[2] & 0xf8) != 0 || !valid_host(host)) {    /* only standard queries */
        return 0;
    }
    *unicast = true;
    for (int i = get16(query + 4); i > 0; i--) {
        bool is_host;
        if (!read_name(query, len, &pos, host, &is_host) || pos + 4 > len) {
            break;
        }
        uint16_t type = get16(query + pos);
        uint16_t class = get16(query + pos + 2);
        pos += 4;
        if (!is_host || (class & ~TOP_BIT) != CLASS_IN || (type != TYPE_A && type != TYPE_AAAA && type != TYPE_ANY)) {
            continue;
        }
        first_type = first_type ? first_type : type;
        ipv4 |= type != TYPE_AAAA;
        ipv6 |= type == TYPE_AAAA;
        if (!(class & TOP_BIT)) {
            *unicast = false;
        }
    }
    if (!ipv4 && !ipv6) {
        return 0;
    }
    if (legacy) {
        *unicast = true;
    }

    uint8_t *p = put_header(answer, legacy ? get16(query) : 0, legacy, ipv4 + !ipv4, ipv4);
    if (legacy) {
        p = put_name(p, host);
        p = put16(p, first_type);
        p = put16(p, CLASS_IN);
    }
    if (ipv4) {
        p = put_record(p, host, TYPE_A, legacy, ip, 4);
    }
    p = put_only_ipv4(p, host, legacy);
    return p - answer;
}

size_t mdns_announcement(const char *host, const uint8_t ip[4], uint8_t answer[MDNS_MAX_ANSWER])
{
    if (!valid_host(host)) {
        return 0;
    }
    uint8_t *p = put_header(answer, 0, 0, 1, 0);
    return put_record(p, host, TYPE_A, false, ip, 4) - answer;
}
