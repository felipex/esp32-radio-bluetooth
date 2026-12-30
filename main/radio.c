/*
 * MP3 web radio over plain HTTP: finds the station and passes what it sends to audio_stream.h.
 *
 * The button and the web page only change the chosen station (station_list.c); radio_task then reconnects.
 * Radio servers send faster than real time when they are behind, so the buffer stays full.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "audio_stream.h"
#include "icy.h"
#include "radio.h"
#include "station_list.h"

#define TAG                  "RADIO"
#define RETRY_MS             (3000)
#define STATS_INTERVAL_MS    (10000)
#define SETTLE_MS            (600)          /* wait for more presses before connecting */
#define DECODE_TIMEOUT_MS    (8000)         /* nothing decoded for this long: it is not MP3 */
#define RETRY_FAILED_MS      (30000)        /* for errors that will hardly go away, unlike a missing answer */
#define MAX_REDIRECTS        (4)

static char s_title[RADIO_TITLE_BYTES];
static TickType_t s_title_start;
static bool s_title_start_known;
static SemaphoreHandle_t s_title_lock;      /* protects the three above */

static icy_t s_icy;                         /* used only by radio_task */
static uint32_t s_metaint;
static const char *volatile s_error = "";
static const char NO_ANSWER[] = "A rádio não respondeu";

static volatile uint32_t s_open_change = UINT32_MAX;    /* the choice being received */

radio_state_t radio_state(void)
{
    if (!audio_stream_active()) {
        return RADIO_NO_SPEAKER;
    }
    if (audio_stream_playing() && s_open_change == station_list_choice()) {
        return RADIO_PLAYING;
    }
    return s_error[0] != '\0' ? RADIO_FAILED : RADIO_CONNECTING;
}

int radio_title(char title[RADIO_TITLE_BYTES])
{
    int elapsed = -1;

    title[0] = '\0';
    if (radio_state() == RADIO_PLAYING) {
        xSemaphoreTake(s_title_lock, portMAX_DELAY);
        strlcpy(title, s_title, RADIO_TITLE_BYTES);
        if (s_title_start_known) {
            elapsed = (xTaskGetTickCount() - s_title_start) / configTICK_RATE_HZ;
        }
        xSemaphoreGive(s_title_lock);
    }
    return elapsed;
}

static void set_title(const char *title)
{
    xSemaphoreTake(s_title_lock, portMAX_DELAY);
    /* some stations repeat the title during the song */
    if (strcmp(s_title, title) != 0) {
        s_title_start = xTaskGetTickCount();
        s_title_start_known = s_title[0] != '\0' && title[0] != '\0';
        strlcpy(s_title, title, sizeof(s_title));
    }
    xSemaphoreGive(s_title_lock);
}

const char *radio_error(void)
{
    return s_error;
}

/* after a choice, if it was a new one */
static void station_changed(uint32_t previous_choice)
{
    if (station_list_choice() != previous_choice) {
        s_error = "";
        audio_stream_mute(false);
    }
}

bool radio_select(int station)
{
    uint32_t previous = station_list_choice();
    bool ok = station_list_select(station);
    station_changed(previous);
    return ok;
}

bool radio_play_url(const char *url, const char *name)
{
    uint32_t previous = station_list_choice();
    bool ok = station_list_select_url(url, name);
    station_changed(previous);
    return ok;
}

void radio_next(void)
{
    radio_select((station_list_current() + 1) % station_list_count());
    ESP_LOGI(TAG, "next station: %d", station_list_current());
}

static bool unsupported(TickType_t opened)
{
    return audio_stream_unsupported() > 5 || (!audio_stream_decoded() && xTaskGetTickCount() - opened > pdMS_TO_TICKS(DECODE_TIMEOUT_MS));
}

/* receive until the connection fails, the speaker stops playing or another station is chosen */
static void receive(esp_http_client_handle_t http, uint32_t change)
{
    static uint8_t s_rx[1024];
    uint32_t received = 0;
    TickType_t opened = xTaskGetTickCount();
    TickType_t last_stats = opened;

    while (audio_stream_active() && station_list_choice() == change) {
        if (unsupported(opened)) {
            s_error = "Formato não suportado: só MP3 a 44,1 kHz";
            ESP_LOGW(TAG, "not MP3 at %d Hz", AUDIO_STREAM_RATE);
            return;
        }
        int n = esp_http_client_read(http, (char *)s_rx, sizeof(s_rx));
        if (n <= 0) {
            ESP_LOGW(TAG, "stream interrupted");
            return;
        }
        received += n;
        bool new_title;
        n = icy_filter(&s_icy, s_rx, n, &new_title);
        if (new_title) {
            ESP_LOGI(TAG, "title: %s", s_icy.title);
            set_title(s_icy.title);
        }
        while (audio_stream_space() < n) {
            if (!audio_stream_active() || station_list_choice() != change || unsupported(opened)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        /* writes less if the loop was left early, and then the outer loop ends as well */
        audio_stream_write(s_rx, n);
        if (audio_stream_decoded()) {
            s_error = "";
        }

        if (xTaskGetTickCount() - last_stats >= pdMS_TO_TICKS(STATS_INTERVAL_MS)) {
            audio_stream_stats_t stats;
            last_stats = xTaskGetTickCount();
            audio_stream_get_stats(&stats);
            ESP_LOGI(TAG, "received %"PRIu32" KB, buffer %u%%, underruns %"PRIu32", skipped %"PRIu32", decode max %"PRIu32
                     " us, BTC stack left %"PRIu32", free heap %"PRIu32" (min %"PRIu32", largest block %u)",
                     received / 1024, stats.buffer_percent, stats.underruns,
                     stats.skipped, stats.decode_max_us, stats.stack_left, esp_get_free_heap_size(), esp_get_minimum_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        }
    }
}

static bool is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

static esp_err_t http_event(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_HEADER && event->header_key != NULL && strcasecmp(event->header_key, "icy-metaint") == 0) {
        s_metaint = strtoul(event->header_value, NULL, 10);
    }
    return ESP_OK;
}

/* send the request, following redirects; returns the final status, or -1 if there was no answer */
static int open_stream(esp_http_client_handle_t http)
{
    for (int i = 0; i <= MAX_REDIRECTS; i++) {
        s_metaint = 0;
        esp_err_t err = esp_http_client_open(http, 0);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "cannot connect: %s", esp_err_to_name(err));
            return -1;
        }
        esp_http_client_fetch_headers(http);
        int status = esp_http_client_get_status_code(http);
        if (!is_redirect(status)) {
            return status;
        }
        /* fails for https, which is disabled in sdkconfig: there is no memory for it */
        if (esp_http_client_set_redirection(http) != ESP_OK ||
                esp_http_client_get_transport_type(http) != HTTP_TRANSPORT_OVER_TCP) {
            return status;
        }
        esp_http_client_close(http);
    }
    return 302;
}

static void play_station(uint32_t change)
{
    static char url[STATION_URL_BYTES];

    /* the number of the station may change while it plays, so it is always read again */
    station_list_current_url(url);

    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 5000,
        .buffer_size = 1024,
        .user_agent = "esp32-radio",
        .event_handler = http_event,
    };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (http == NULL) {
        ESP_LOGE(TAG, "cannot open %s", url);
        s_error = "Endereço inválido";
        return;
    }
    ESP_LOGI(TAG, "opening %s", url);
    set_title("");
    esp_http_client_set_header(http, "Icy-MetaData", "1");    /* ask for the song titles */
    int status = open_stream(http);
    if (station_list_choice() != change) {
        /* the user has already chosen another one: this result no longer matters */
    } else if (status == 200) {
        ESP_LOGI(TAG, "receiving");
        icy_init(&s_icy, s_metaint);
        audio_stream_begin();
        s_open_change = change;
        station_list_save(change);
        receive(http, change);
    } else if (is_redirect(status)) {
        s_error = "Esta rádio exige https, que a placa não suporta";
    } else {
        ESP_LOGW(TAG, "status %d", status);
        s_error = status < 0 ? NO_ANSWER : "A rádio recusou a conexão";
    }
    esp_http_client_cleanup(http);
}

static void radio_task(void *arg)
{
    uint32_t change = station_list_choice();

    for (;;) {
        /* connect only when the speaker is playing: Wi-Fi traffic slows down the Bluetooth connection */
        while (!audio_stream_active()) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (station_list_choice() != change) {
            /* silence the old station at once, then wait until the user stops changing it */
            audio_stream_flush();
            while ((audio_stream_flushing() && audio_stream_active()) || xTaskGetTickCount() - station_list_choice_time() < pdMS_TO_TICKS(SETTLE_MS)) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            change = station_list_choice();
        }
        play_station(change);
        int retry_ms = s_error[0] != '\0' && s_error != NO_ANSWER ? RETRY_FAILED_MS : RETRY_MS;
        for (int waited = 0; waited < retry_ms && station_list_choice() == change; waited += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

bool radio_start(void)
{
    bool list_ok = station_list_init();
    s_title_lock = xSemaphoreCreateMutex();
    if (!list_ok || s_title_lock == NULL || !audio_stream_init()) {
        ESP_LOGE(TAG, "out of memory");
        return false;
    }

    return xTaskCreate(radio_task, "radio", 4096, NULL, 5, NULL) == pdPASS;
}
