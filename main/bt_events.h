/* The latest Bluetooth events, kept in RAM and shown at /log: opening the serial port to see them would
 * reset the board. */
#pragma once

#include <stddef.h>

/* what must be a string literal; code is shown in hexadecimal unless it is 0. Can be called from any task. */
void bt_events_add(const char *what, int code);

/* write the nth event, starting from the oldest, as a line of text; returns 0 after the last one */
size_t bt_events_line(int n, char *line, size_t size);
