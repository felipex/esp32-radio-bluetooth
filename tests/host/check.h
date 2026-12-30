/* Minimal support for the tests that run on the PC. */
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
            exit(1); \
        } \
    } while (0)

/* a copy of the exact size, so that the address sanitizer notices reads past the end */
static inline void *exact_copy(const void *data, size_t len)
{
    void *copy = malloc(len > 0 ? len : 1);
    memcpy(copy, data, len);
    return copy;
}
