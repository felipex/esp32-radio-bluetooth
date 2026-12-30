/* Makes the board reachable at http://<CONFIG_WEBRADIO_HOSTNAME>.local */
#pragma once

#include "esp_netif.h"

/* call every time the network gets an address */
void local_name_start(esp_netif_t *netif);
