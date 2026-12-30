#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "bt_events.h"

#define MAX_EVENTS    (24)

typedef struct {
    uint32_t seconds;     /* since the board started */
    const char *what;
    int code;
    uint32_t repeated;    /* times it happened in a row */
} bt_event_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bt_event_t s_events[MAX_EVENTS];
static uint32_t s_count;

void bt_events_add(const char *what, int code)
{
    uint32_t now = esp_timer_get_time() / 1000000;

    portENTER_CRITICAL(&s_mux);
    bt_event_t *last = &s_events[(s_count + MAX_EVENTS - 1) % MAX_EVENTS];
    if (s_count > 0 && last->what == what && last->code == code) {
        /* a speaker that is off must not push everything else out */
        last->repeated++;
        last->seconds = now;
    } else {
        s_events[s_count++ % MAX_EVENTS] = (bt_event_t) {
            .seconds = now, .what = what, .code = code, .repeated = 1
        };
    }
    portEXIT_CRITICAL(&s_mux);
}

size_t bt_events_line(int n, char *line, size_t size)
{
    uint32_t now = esp_timer_get_time() / 1000000;
    bt_event_t event;

    portENTER_CRITICAL(&s_mux);
    uint32_t first = s_count > MAX_EVENTS ? s_count - MAX_EVENTS : 0;
    bool found = first + n < s_count;
    if (found) {
        event = s_events[(first + n) % MAX_EVENTS];
    }
    portEXIT_CRITICAL(&s_mux);
    if (!found) {
        return 0;
    }

    char code[16] = "";
    char repeated[24] = "";
    if (event.code != 0) {
        snprintf(code, sizeof(code), " (0x%x)", event.code);
    }
    if (event.repeated > 1) {
        snprintf(repeated, sizeof(repeated), ", %"PRIu32" vezes", event.repeated);
    }
    uint32_t ago = now - event.seconds;
    return snprintf(line, size, "há %"PRIu32" min %02"PRIu32" s: %s%s%s\n", ago / 60, ago % 60, event.what, code, repeated);
}
