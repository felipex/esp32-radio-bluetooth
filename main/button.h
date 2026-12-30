#pragma once

/* Watch a button that connects the pin to ground. on_press is called from the timer task, once per press: it must be
 * quick. */
void button_start(int gpio, void (*on_press)(void));
