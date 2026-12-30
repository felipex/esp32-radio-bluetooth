#pragma once

#include "esp_a2dp_api.h"

/* ask for the configuration that this project prefers, if the speaker supports it */
void codec_set_preferred(esp_a2d_conn_hdl_t conn_hdl, const esp_a2d_mcc_t *sink_caps);
