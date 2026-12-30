/* Just enough of ESP-IDF for station_list.c on the PC, with a single task. */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef uint32_t TickType_t;
#define portMAX_DELAY    UINT32_MAX
size_t strlcpy(char *dst, const char *src, size_t size);
