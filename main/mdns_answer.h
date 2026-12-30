/* The part of mDNS needed for http://<host>.local: the answer to a query for the address of this board.
 * Does not depend on ESP-IDF. The complete component from Espressif takes ~8 KB of RAM, which is not available. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MDNS_MAX_ANSWER    (256)

/* Write the answer to a query, returning its length, or 0 if it does not ask for this host. legacy: the query did not
 * come from port 5353, so it expects a conventional DNS answer. *unicast: answer only to who asked. */
size_t mdns_answer(const uint8_t *query, size_t len, const char *host, const uint8_t ip[4], bool legacy,
                   uint8_t answer[MDNS_MAX_ANSWER], bool *unicast);

/* write the message that announces the board */
size_t mdns_announcement(const char *host, const uint8_t ip[4], uint8_t answer[MDNS_MAX_ANSWER]);
