#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "button.h"

#define POLL_MS    (30)

static int s_gpio;
static void (*s_on_press)(void);

static void button_poll(TimerHandle_t tmr)
{
    static bool s_was_down = false;
    static bool s_handled = false;
    bool down = gpio_get_level(s_gpio) == 0;

    /* two equal readings in a row, to ignore contact bounce */
    if (down && s_was_down && !s_handled) {
        s_handled = true;
        s_on_press();
    } else if (!down && !s_was_down) {
        s_handled = false;
    }
    s_was_down = down;
}

void button_start(int gpio, void (*on_press)(void))
{
    const gpio_config_t button = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };

    s_gpio = gpio;
    s_on_press = on_press;
    ESP_ERROR_CHECK(gpio_config(&button));
    TimerHandle_t tmr = xTimerCreate("button", pdMS_TO_TICKS(POLL_MS), pdTRUE, NULL, button_poll);
    if (tmr != NULL) {
        xTimerStart(tmr, 0);
    }
}
