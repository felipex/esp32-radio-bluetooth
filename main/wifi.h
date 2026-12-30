#pragma once

#include <stdbool.h>

/* true when a Wi-Fi network is configured in menuconfig */
bool wifi_is_configured(void);

/* connect and stay connected; NVS must be initialized */
void wifi_start(void);
