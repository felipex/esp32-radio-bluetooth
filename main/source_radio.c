/*
 * MP3 web radio over plain HTTP.
 *
 * radio_task is the only writer of the stream buffer and audio_source_read(), in the Bluetooth BTC task,
 * the only reader. MP3 is decoded in that task, one frame at a time, which avoids a second (PCM) buffer.
 * The button and the web page only change s_station; radio_task then reconnects, and the reader empties the buffer.
 * Radio servers send faster than real time when they are behind, so the buffer stays full.
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "driver/gpio.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "audio_source.h"
#include "mp3_stream.h"
#include "nvs.h"
#include "radio.h"
#include "stations.h"
#include "web.h"

#define TAG                  "RADIO"
#define BUFFER_BYTES         (18 * 1024)    /* with the ~11 KB that wait in the TCP window, ~1.8 s at 128 kbps */
#define PREBUFFER_BYTES      (15 * 1024)    /* collected before playback (re)starts */
#define PLAYER_IDLE_MS       (2000)         /* no reads for this long: the speaker is not playing */
#define RETRY_MS             (3000)
#define STATS_INTERVAL_MS    (10000)
#define MAX_TRIES            (8)            /* decode attempts per frame, to bound the time spent in the BTC task */

#define BUTTON_POLL_MS       (30)
#define BUTTON_SETTLE_MS     (600)          /* wait for more presses before connecting */
#define NVS_NAMESPACE        "radio"
#define NVS_KEY              "station"
#define NVS_KEY_URL          "url"
#define NVS_KEY_NAME         "name"
#define DECODE_TIMEOUT_MS    (8000)         /* nothing decoded for this long: it is not MP3 */
#define RETRY_FAILED_MS      (30000)        /* for errors that will hardly go away */
#define MAX_REDIRECTS        (4)
#define BUILTIN_STATIONS     ((int)(sizeof(s_stations) / sizeof(s_stations[0])))

typedef struct {
    char url[RADIO_URL_BYTES];
    char name[RADIO_NAME_BYTES];
} custom_station_t;

static SemaphoreHandle_t s_lock;            /* protects s_custom */
static custom_station_t s_custom;           /* chosen by address; none if the url is empty */
static const char *volatile s_error = "";

static StreamBufferHandle_t s_buffer;
static volatile int s_station;              /* the chosen one */
static volatile uint32_t s_change;          /* incremented on every choice, after s_station */
static volatile uint32_t s_open_change = UINT32_MAX;    /* the choice being received */
static volatile TickType_t s_last_change;
static volatile bool s_flush;               /* set by radio_task, cleared by the reader once the buffer is empty */
static volatile TickType_t s_last_read;
static volatile bool s_has_read;
static volatile bool s_playing;
static volatile uint32_t s_underruns;
static volatile uint32_t s_skipped;
static volatile uint32_t s_unsupported;     /* in a row */
static volatile bool s_decoded;             /* something was played since the station was opened */
static volatile uint32_t s_decode_max_us;
static volatile uint32_t s_stack_left;

static size_t pull(uint8_t *data, size_t len)
{
    return xStreamBufferReceive(s_buffer, data, len, 0);
}

/* returns the number of stereo samples decoded, 0 if there is nothing to play now */
static size_t next_frame(int16_t *pcm)
{
    size_t samples;

    if (s_flush) {
        while (pull((uint8_t *)pcm, 2 * MP3_FRAME_SAMPLES * sizeof(int16_t)) > 0) {
        }
        mp3_stream_reset();
        s_playing = false;
        s_flush = false;
    }
    if (!s_playing) {
        if (xStreamBufferBytesAvailable(s_buffer) < PREBUFFER_BYTES) {
            return 0;
        }
        s_playing = true;
    }
    for (int i = 0; i < MAX_TRIES; i++) {
        int64_t start = esp_timer_get_time();
        mp3_stream_result_t result = mp3_stream_decode(pull, pcm, &samples);
        uint32_t took = esp_timer_get_time() - start;
        if (took > s_decode_max_us) {
            s_decode_max_us = took;
        }

        switch (result) {
        case MP3_STREAM_OK:
            s_unsupported = 0;
            s_decoded = true;
            return samples;
        case MP3_STREAM_NEED_DATA:
            s_playing = false;
            s_underruns++;
            return 0;
        case MP3_STREAM_UNSUPPORTED:
            s_unsupported++;
            return 0;
        case MP3_STREAM_SKIPPED:
            s_skipped++;
            break;
        }
    }
    return 0;
}

void audio_source_read(uint8_t *data, int32_t len)
{
    static int16_t s_pcm[2 * MP3_FRAME_SAMPLES];
    static size_t s_pcm_pos = 0;     /* bytes */
    static size_t s_pcm_len = 0;

    s_last_read = xTaskGetTickCount();
    s_has_read = true;
    while (len > 0) {
        if (s_pcm_pos == s_pcm_len) {
            s_pcm_pos = 0;
            s_pcm_len = s_buffer != NULL ? next_frame(s_pcm) * 2 * sizeof(int16_t) : 0;
            if (s_pcm_len == 0) {
                memset(data, 0, len);
                break;
            }
        }
        size_t n = s_pcm_len - s_pcm_pos;
        if (n > len) {
            n = len;
        }
        memcpy(data, (uint8_t *)s_pcm + s_pcm_pos, n);
        s_pcm_pos += n;
        data += n;
        len -= n;
    }
    s_stack_left = uxTaskGetStackHighWaterMark(NULL);
}

static bool player_active(void)
{
    return s_has_read && xTaskGetTickCount() - s_last_read < pdMS_TO_TICKS(PLAYER_IDLE_MS);
}

int radio_station_count(void)
{
    return s_custom.url[0] != '\0' ? BUILTIN_STATIONS + 1 : BUILTIN_STATIONS;
}

void radio_station_name(int station, char name[RADIO_NAME_BYTES])
{
    if (station < BUILTIN_STATIONS) {
        strlcpy(name, s_stations[station].name, RADIO_NAME_BYTES);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(name, s_custom.name, RADIO_NAME_BYTES);
    xSemaphoreGive(s_lock);
}

int radio_station(void)
{
    return s_station;
}

radio_state_t radio_state(void)
{
    if (!player_active()) {
        return RADIO_NO_SPEAKER;
    }
    if (s_playing && !s_flush && s_open_change == s_change && s_decoded) {
        return RADIO_PLAYING;
    }
    return s_error[0] != '\0' ? RADIO_FAILED : RADIO_CONNECTING;
}

const char *radio_error(void)
{
    return s_error;
}

static void change_to(int station)
{
    s_last_change = xTaskGetTickCount();
    s_error = "";
    s_station = station;
    s_change++;
}

bool radio_select(int station)
{
    if (station < 0 || station >= radio_station_count()) {
        return false;
    }
    if (station != s_station) {
        change_to(station);
    }
    return true;
}

/* copy text from the network, keeping it safe to put in JSON and in the list of names */
static void copy_clean(char *dst, const char *src, size_t size)
{
    strlcpy(dst, src, size);
    for (char *c = dst; *c != '\0'; c++) {
        if ((unsigned char)*c < ' ' || *c == '"' || *c == '\\' || *c == 0x7f) {
            *c = ' ';
        }
    }
}

bool radio_play_url(const char *url, const char *name)
{
    if (strncmp(url, "http://", 7) != 0 || url[7] == '\0' || strlen(url) >= RADIO_URL_BYTES ||
            name[0] == '\0' || strlen(name) >= RADIO_NAME_BYTES) {
        return false;
    }
    for (const char *c = url; *c != '\0'; c++) {
        if (*c <= ' ' || *c >= 0x7f) {
            return false;
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_custom.url, url, sizeof(s_custom.url));
    copy_clean(s_custom.name, name, sizeof(s_custom.name));
    xSemaphoreGive(s_lock);
    change_to(BUILTIN_STATIONS);
    return true;
}

static void button_poll(TimerHandle_t tmr)
{
    static bool s_was_down = false;
    static bool s_handled = false;
    bool down = gpio_get_level(CONFIG_EXAMPLE_RADIO_BUTTON_GPIO) == 0;

    /* two equal readings in a row, to ignore contact bounce */
    if (down && s_was_down && !s_handled) {
        s_handled = true;
        radio_select((s_station + 1) % radio_station_count());
        ESP_LOGI(TAG, "button: station %d", s_station);
    } else if (!down && !s_was_down) {
        s_handled = false;
    }
    s_was_down = down;
}

static void load_station(void)
{
    nvs_handle_t nvs;
    uint8_t saved = 0;

    strlcpy(s_custom.url, CONFIG_EXAMPLE_RADIO_URL, sizeof(s_custom.url));
    strlcpy(s_custom.name, "Rádio do menuconfig", sizeof(s_custom.name));
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        custom_station_t *custom = calloc(1, sizeof(*custom));
        size_t url_len = RADIO_URL_BYTES;
        size_t name_len = RADIO_NAME_BYTES;
        if (custom != NULL && nvs_get_str(nvs, NVS_KEY_URL, custom->url, &url_len) == ESP_OK &&
                nvs_get_str(nvs, NVS_KEY_NAME, custom->name, &name_len) == ESP_OK) {
            s_custom = *custom;
        }
        free(custom);
        nvs_get_u8(nvs, NVS_KEY, &saved);
        nvs_close(nvs);
    }
    s_station = saved < radio_station_count() ? saved : 0;
}

/* only values that changed are written to the flash */
static void save_station(int station, const custom_station_t *playing)
{
    static custom_station_t s_saved;
    nvs_handle_t nvs;
    uint8_t saved = 0;

    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    if (nvs_get_u8(nvs, NVS_KEY, &saved) != ESP_OK || saved != station) {
        nvs_set_u8(nvs, NVS_KEY, station);
    }
    if (station == BUILTIN_STATIONS && strcmp(s_saved.url, playing->url) != 0) {
        s_saved = *playing;
        nvs_set_str(nvs, NVS_KEY_URL, playing->url);
        nvs_set_str(nvs, NVS_KEY_NAME, playing->name);
    }
    nvs_commit(nvs);
    nvs_close(nvs);
}

static bool unsupported(TickType_t opened)
{
    return s_unsupported > 5 || (!s_decoded && xTaskGetTickCount() - opened > pdMS_TO_TICKS(DECODE_TIMEOUT_MS));
}

/* receive until the connection fails, the speaker stops playing or another station is chosen */
static void receive(esp_http_client_handle_t http, uint32_t change)
{
    static uint8_t s_rx[1024];
    uint32_t received = 0;
    TickType_t opened = xTaskGetTickCount();
    TickType_t last_stats = opened;

    while (player_active() && s_change == change) {
        if (unsupported(opened)) {
            s_error = "Formato não suportado: só MP3 a 44,1 kHz";
            ESP_LOGW(TAG, "not MP3 at %d Hz", MP3_SAMPLE_RATE);
            return;
        }
        int n = esp_http_client_read(http, (char *)s_rx, sizeof(s_rx));
        if (n <= 0) {
            ESP_LOGW(TAG, "stream interrupted");
            return;
        }
        received += n;
        while (xStreamBufferSpacesAvailable(s_buffer) < n) {
            if (!player_active() || s_change != change || unsupported(opened)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        /* writes less if the loop was left early, and then the outer loop ends as well */
        xStreamBufferSend(s_buffer, s_rx, n, 0);
        if (s_decoded) {
            s_error = "";
        }

        if (xTaskGetTickCount() - last_stats >= pdMS_TO_TICKS(STATS_INTERVAL_MS)) {
            last_stats = xTaskGetTickCount();
            ESP_LOGI(TAG, "received %"PRIu32" KB, buffer %u%%, underruns %"PRIu32", skipped %"PRIu32", decode max %"PRIu32
                     " us, BTC stack left %"PRIu32", free heap %"PRIu32" (min %"PRIu32")",
                     received / 1024, (unsigned)(xStreamBufferBytesAvailable(s_buffer) * 100 / BUFFER_BYTES), s_underruns,
                     s_skipped, s_decode_max_us, s_stack_left, esp_get_free_heap_size(), esp_get_minimum_free_heap_size());
        }
    }
}

static bool is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

/* send the request, following redirects; returns the final status, or -1 if there was no answer */
static int open_stream(esp_http_client_handle_t http)
{
    for (int i = 0; i <= MAX_REDIRECTS; i++) {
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

static void play_station(int station, uint32_t change)
{
    static custom_station_t s_playing_custom;
    const char *url;

    if (station < BUILTIN_STATIONS) {
        url = s_stations[station].url;
    } else {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_playing_custom = s_custom;
        xSemaphoreGive(s_lock);
        url = s_playing_custom.url;
    }

    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 5000,
        .buffer_size = 1024,
        .user_agent = "esp32-radio",
    };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (http == NULL) {
        ESP_LOGE(TAG, "cannot open %s", url);
        s_error = "Endereço inválido";
        return;
    }
    ESP_LOGI(TAG, "opening %s", url);
    int status = open_stream(http);
    if (s_change != change) {
        /* the user has already chosen another one: this result no longer matters */
    } else if (status == 200) {
        ESP_LOGI(TAG, "receiving");
        s_unsupported = 0;
        s_decoded = false;
        s_open_change = change;
        save_station(station, &s_playing_custom);
        receive(http, change);
    } else if (is_redirect(status)) {
        s_error = "Esta rádio exige https, que a placa não suporta";
    } else {
        ESP_LOGW(TAG, "status %d", status);
        s_error = status < 0 ? "A rádio não respondeu" : "A rádio recusou a conexão";
    }
    esp_http_client_cleanup(http);
}

static void radio_task(void *arg)
{
    uint32_t change = s_change;
    int station = s_station;

    for (;;) {
        /* connect only when the speaker is playing: Wi-Fi traffic slows down the Bluetooth connection */
        while (!player_active()) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (s_change != change) {
            /* silence the old station at once, then wait until the user stops changing it */
            s_flush = true;
            while ((s_flush && player_active()) || xTaskGetTickCount() - s_last_change < pdMS_TO_TICKS(BUTTON_SETTLE_MS)) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            change = s_change;
            station = s_station;
        }
        play_station(station, change);
        int retry_ms = s_error[0] != '\0' ? RETRY_FAILED_MS : RETRY_MS;
        for (int waited = 0; waited < retry_ms && s_change == change; waited += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

void audio_source_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    load_station();
    /* the buffer is created last: audio_source_read() plays silence until it exists */
    if (s_lock == NULL || !mp3_stream_init() || (s_buffer = xStreamBufferCreate(BUFFER_BYTES, 1)) == NULL) {
        ESP_LOGE(TAG, "out of memory");
        return;
    }

    const gpio_config_t button = {
        .pin_bit_mask = 1ULL << CONFIG_EXAMPLE_RADIO_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&button));
    TimerHandle_t tmr = xTimerCreate("radioBtn", pdMS_TO_TICKS(BUTTON_POLL_MS), pdTRUE, NULL, button_poll);
    if (tmr != NULL) {
        xTimerStart(tmr, 0);
    }
    xTaskCreate(radio_task, "radio", 4096, NULL, 5, NULL);
    web_start();
}
