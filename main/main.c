/* Puts the parts together: the radio fills audio_stream.h, and the speaker of bt_speaker.h empties it. */
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "audio_stream.h"
#include "bt_events.h"
#include "bt_speaker.h"
#include "button.h"
#include "radio.h"
#include "speaker_events.h"
#include "test_tone.h"
#include "web.h"
#include "wifi.h"

#define TAG               "MAIN"
#define START_RETRY_MS    (5000)    /* before restarting, if Bluetooth does not start */

static void on_speaker_event(bt_speaker_event_t event, int code)
{
    if (event == BT_SPEAKER_STUCK) {
        ESP_LOGE(TAG, "restarting to recover Bluetooth");
        esp_restart();    /* the station is remembered */
    }
    bt_events_add(speaker_event_text(event), code);
}

static void log_start(void)
{
    esp_reset_reason_t reason = esp_reset_reason();

    if (reason == ESP_RST_SW) {
        bt_events_add("a placa se reiniciou: o Bluetooth tinha travado", 0);
    } else {
        bt_events_add("placa ligada, motivo", reason);
    }
}

static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

void app_main(void)
{
    bool wifi = wifi_is_configured();
    const bt_speaker_config_t speaker = {
        .local_name = "ESP_A2DP_SRC",
        .peer_addr = CONFIG_EXAMPLE_PEER_DEVICE_ADDR,
        .peer_name = CONFIG_EXAMPLE_PEER_DEVICE_NAME,
#if CONFIG_EXAMPLE_SSP_ENABLED
        .ssp = true,
#endif
        .read_pcm = wifi ? audio_stream_read : test_tone_read,
        .on_event = on_speaker_event,
    };

    log_start();
    init_nvs();
    if (!bt_speaker_init(&speaker)) {
        /* without Bluetooth the board is useless, and the cause may be temporary */
        vTaskDelay(pdMS_TO_TICKS(START_RETRY_MS));
        esp_restart();
    }
    if (wifi) {
        wifi_start();
        /* the board has no use for the button or the page without the radio */
        if (radio_start()) {
            button_start(CONFIG_EXAMPLE_RADIO_BUTTON_GPIO, radio_next);
            web_start();
        }
    } else {
        ESP_LOGW(TAG, "Wi-Fi not configured, playing the test tone");
        test_tone_init();
    }
    bt_speaker_start();
}
