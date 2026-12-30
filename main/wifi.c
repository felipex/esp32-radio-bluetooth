#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "local_name.h"
#include "wifi.h"

#define TAG              "WIFI"
#define WIFI_RETRY_MS    (5000)    /* scanning non-stop would starve Bluetooth of radio time */

static TimerHandle_t s_retry_tmr;

bool wifi_is_configured(void)
{
    return CONFIG_WEBRADIO_WIFI_SSID[0] != '\0';
}

static void retry_cb(TimerHandle_t tmr)
{
    esp_wifi_connect();
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "Wi-Fi disconnected, reason %d; retrying in %d s", event->reason, WIFI_RETRY_MS / 1000);
        xTimerStart(s_retry_tmr, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        ESP_LOGI(TAG, "ready, address " IPSTR ", http://%s.local", IP2STR(&event->ip_info.ip), CONFIG_WEBRADIO_HOSTNAME);
        local_name_start(event->esp_netif);
    }
}

void wifi_start(void)
{
    s_retry_tmr = xTimerCreate("wifiRetry", pdMS_TO_TICKS(WIFI_RETRY_MS), pdFALSE, NULL, retry_cb);
    if (s_retry_tmr == NULL) {
        ESP_LOGE(TAG, "out of memory");
        return;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(netif, CONFIG_WEBRADIO_HOSTNAME);

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_handler, NULL));

    /* the default modem-sleep mode is kept: it is required while Bluetooth is running */
    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, CONFIG_WEBRADIO_WIFI_SSID, sizeof(wifi_cfg.sta.ssid));
    strncpy((char *)wifi_cfg.sta.password, CONFIG_WEBRADIO_WIFI_PASSWORD, sizeof(wifi_cfg.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    /* a 40 MHz channel would cover half of the band Bluetooth hops over */
    ESP_ERROR_CHECK(esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20));
    ESP_ERROR_CHECK(esp_wifi_start());
}
