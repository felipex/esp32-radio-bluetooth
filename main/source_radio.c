/*
 * MP3 web radio over plain HTTP.
 *
 * radio_task is the only writer of the stream buffer and audio_source_read(), in the Bluetooth BTC task,
 * the only reader. MP3 is decoded in that task, one frame at a time, which avoids a second (PCM) buffer.
 * The button and the web page only change s_station; radio_task then reconnects, and the reader empties the buffer.
 * Radio servers send faster than real time when they are behind, so the buffer stays full.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "audio_source.h"
#include "icy.h"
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
#define RETRY_FAILED_MS      (30000)        /* for errors that will hardly go away, unlike a missing answer */
#define MAX_REDIRECTS        (4)
#define BUILTIN_STATIONS     ((int)(sizeof(s_stations) / sizeof(s_stations[0])))

typedef struct {
    char url[RADIO_URL_BYTES];
    char name[RADIO_NAME_BYTES];
} custom_station_t;

/* Protects s_custom, s_favorites and changes of s_station. Favorites are only in NVS, to save RAM: the address
 * is in the key u<slot> and the name in n<slot>. */
static SemaphoreHandle_t s_lock;
static volatile uint32_t s_favorites;       /* bit mask of the slots in use */
static volatile uint32_t s_list_version;
static char s_title[RADIO_TITLE_BYTES];     /* also protected by s_lock, as the next two */
static TickType_t s_title_start;
static bool s_title_start_known;

static icy_t s_icy;                         /* used only by radio_task */
static uint32_t s_metaint;
static custom_station_t s_custom;           /* chosen by address; none if the url is empty */
static const char *volatile s_error = "";
static const char NO_ANSWER[] = "A rádio não respondeu";

/* Muted if equal to MUTED. Kept when the board restarts by itself to recover the Bluetooth connection, so that the
 * sound does not come back unexpectedly. */
#define MUTED                (0x4d554445)
static RTC_NOINIT_ATTR volatile uint32_t s_mute;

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

    uint8_t *start = data;
    int32_t total = len;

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
    if (radio_muted()) {
        memset(start, 0, total);
    }
    s_stack_left = uxTaskGetStackHighWaterMark(NULL);
}

static bool player_active(void)
{
    /* read before the clock: the BTC task updates it at any moment, and a time in the future would look very old */
    TickType_t last_read = s_last_read;
    return s_has_read && xTaskGetTickCount() - last_read < pdMS_TO_TICKS(PLAYER_IDLE_MS);
}

static esp_err_t favorite_get(int slot, char field, char *value, size_t size)
{
    nvs_handle_t nvs;
    char key[8];

    value[0] = '\0';
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        snprintf(key, sizeof(key), "%c%d", field, slot);
        err = nvs_get_str(nvs, key, value, &size);
        nvs_close(nvs);
    }
    return err;
}

/* the slot of the nth favorite, or -1 */
static int favorite_slot(int n)
{
    for (int slot = 0; slot < RADIO_MAX_FAVORITES; slot++) {
        if ((s_favorites & (1U << slot)) && n-- == 0) {
            return slot;
        }
    }
    return -1;
}

int radio_builtin_count(void)
{
    return BUILTIN_STATIONS;
}

int radio_favorite_count(void)
{
    return __builtin_popcount(s_favorites);
}

static int custom_station(void)
{
    return BUILTIN_STATIONS + radio_favorite_count();
}

int radio_station_count(void)
{
    return custom_station() + (s_custom.url[0] != '\0' ? 1 : 0);
}

uint32_t radio_list_version(void)
{
    return s_list_version;
}

/* with s_lock taken */
static void get_url(int station, char url[RADIO_URL_BYTES])
{
    if (station < BUILTIN_STATIONS) {
        strlcpy(url, s_stations[station].url, RADIO_URL_BYTES);
    } else if (station < custom_station()) {
        favorite_get(favorite_slot(station - BUILTIN_STATIONS), 'u', url, RADIO_URL_BYTES);
    } else {
        strlcpy(url, s_custom.url, RADIO_URL_BYTES);
    }
}

void radio_station_name(int station, char name[RADIO_NAME_BYTES])
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (station < BUILTIN_STATIONS) {
        strlcpy(name, s_stations[station].name, RADIO_NAME_BYTES);
    } else if (station < custom_station()) {
        favorite_get(favorite_slot(station - BUILTIN_STATIONS), 'n', name, RADIO_NAME_BYTES);
    } else {
        strlcpy(name, s_custom.name, RADIO_NAME_BYTES);
    }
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

int radio_title(char title[RADIO_TITLE_BYTES])
{
    int elapsed = -1;

    title[0] = '\0';
    if (radio_state() == RADIO_PLAYING) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        strlcpy(title, s_title, RADIO_TITLE_BYTES);
        if (s_title_start_known) {
            elapsed = (xTaskGetTickCount() - s_title_start) / configTICK_RATE_HZ;
        }
        xSemaphoreGive(s_lock);
    }
    return elapsed;
}

static void set_title(const char *title)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* some stations repeat the title during the song */
    if (strcmp(s_title, title) != 0) {
        s_title_start = xTaskGetTickCount();
        s_title_start_known = s_title[0] != '\0' && title[0] != '\0';
        strlcpy(s_title, title, sizeof(s_title));
    }
    xSemaphoreGive(s_lock);
}

void radio_url(char url[RADIO_URL_BYTES])
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    get_url(s_station, url);
    xSemaphoreGive(s_lock);
}

const char *radio_error(void)
{
    return s_error;
}

/* with s_lock taken */
static void change_to(int station)
{
    s_last_change = xTaskGetTickCount();
    s_error = "";
    s_station = station;
    s_mute = 0;
    s_change++;
}

void radio_mute(bool mute)
{
    s_mute = mute ? MUTED : 0;
}

bool radio_muted(void)
{
    return s_mute == MUTED;
}

bool radio_select(int station)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = station >= 0 && station < radio_station_count();
    if (ok && station != s_station) {
        change_to(station);
    }
    xSemaphoreGive(s_lock);
    return ok;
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
    static char s_known[RADIO_URL_BYTES];    /* protected by s_lock */
    int station = 0;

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
    for (; station < custom_station(); station++) {
        get_url(station, s_known);
        if (strcmp(s_known, url) == 0) {
            break;
        }
    }
    if (station == custom_station()) {
        strlcpy(s_custom.url, url, sizeof(s_custom.url));
        copy_clean(s_custom.name, name, sizeof(s_custom.name));
        s_list_version++;
    }
    change_to(station);
    xSemaphoreGive(s_lock);
    return true;
}

/* save what is chosen now, with s_lock taken; NVS does not rewrite values that did not change */
static void save_choice(nvs_handle_t nvs)
{
    nvs_set_u8(nvs, NVS_KEY, s_station);
    if (s_custom.url[0] != '\0') {
        nvs_set_str(nvs, NVS_KEY_URL, s_custom.url);
        nvs_set_str(nvs, NVS_KEY_NAME, s_custom.name);
    } else {
        nvs_erase_key(nvs, NVS_KEY_URL);
        nvs_erase_key(nvs, NVS_KEY_NAME);
    }
    nvs_commit(nvs);
}

bool radio_favorite_add(int station, uint32_t list_version)
{
    nvs_handle_t nvs;
    char url_key[8];
    char name_key[8];
    int slot = 0;
    bool ok = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    while (s_favorites & (1U << slot)) {
        slot++;
    }
    if (list_version == s_list_version && station == custom_station() && s_custom.url[0] != '\0' &&
            slot < RADIO_MAX_FAVORITES && nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        snprintf(url_key, sizeof(url_key), "u%d", slot);
        snprintf(name_key, sizeof(name_key), "n%d", slot);
        ok = nvs_set_str(nvs, url_key, s_custom.url) == ESP_OK && nvs_set_str(nvs, name_key, s_custom.name) == ESP_OK;
        if (ok) {
            bool playing_it = s_station == station;
            s_custom.url[0] = '\0';
            s_favorites |= 1U << slot;
            for (int n = 0; playing_it && n < radio_favorite_count(); n++) {
                if (favorite_slot(n) == slot) {
                    s_station = BUILTIN_STATIONS + n;
                }
            }
            s_list_version++;
            save_choice(nvs);
        } else {
            nvs_erase_key(nvs, url_key);
        }
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool radio_favorite_remove(int station, uint32_t list_version)
{
    nvs_handle_t nvs;
    char key[8];
    bool ok = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (list_version == s_list_version && station >= BUILTIN_STATIONS && station < custom_station() &&
            nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        int slot = favorite_slot(station - BUILTIN_STATIONS);
        if (s_station == station) {
            /* it goes on playing, as if it had just been searched for */
            favorite_get(slot, 'u', s_custom.url, sizeof(s_custom.url));
            favorite_get(slot, 'n', s_custom.name, sizeof(s_custom.name));
        }
        snprintf(key, sizeof(key), "u%d", slot);
        ok = nvs_erase_key(nvs, key) == ESP_OK;
        key[0] = 'n';
        nvs_erase_key(nvs, key);
        s_favorites &= ~(1U << slot);
        if (s_station == station) {
            s_station = custom_station();
        } else if (s_station > station) {
            s_station--;
        }
        s_list_version++;
        save_choice(nvs);
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
    return ok;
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
        for (int slot = 0; slot < RADIO_MAX_FAVORITES; slot++) {
            char url_key[8];
            char name_key[8];
            size_t len;
            snprintf(url_key, sizeof(url_key), "u%d", slot);
            snprintf(name_key, sizeof(name_key), "n%d", slot);
            if (nvs_get_str(nvs, url_key, NULL, &len) == ESP_OK && nvs_get_str(nvs, name_key, NULL, &len) == ESP_OK) {
                s_favorites |= 1U << slot;
            }
        }
        nvs_close(nvs);
    }
    s_list_version = esp_random() & 0xffff;    /* so that a page open since before a restart notices it */
    s_station = saved < radio_station_count() ? saved : 0;
}

/* remember the station once it is known to work */
static void save_station(uint32_t change)
{
    nvs_handle_t nvs;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_change == change && nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        save_choice(nvs);
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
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
        bool new_title;
        n = icy_filter(&s_icy, s_rx, n, &new_title);
        if (new_title) {
            ESP_LOGI(TAG, "title: %s", s_icy.title);
            set_title(s_icy.title);
        }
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
                     " us, BTC stack left %"PRIu32", free heap %"PRIu32" (min %"PRIu32", largest block %u)",
                     received / 1024, (unsigned)(xStreamBufferBytesAvailable(s_buffer) * 100 / BUFFER_BYTES), s_underruns,
                     s_skipped, s_decode_max_us, s_stack_left, esp_get_free_heap_size(), esp_get_minimum_free_heap_size(),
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
    static char url[RADIO_URL_BYTES];

    /* the number of the station may change while it plays, so it is always read again */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    get_url(s_station, url);
    xSemaphoreGive(s_lock);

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
    if (s_change != change) {
        /* the user has already chosen another one: this result no longer matters */
    } else if (status == 200) {
        ESP_LOGI(TAG, "receiving");
        icy_init(&s_icy, s_metaint);
        s_unsupported = 0;
        s_decoded = false;
        s_open_change = change;
        save_station(change);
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
    uint32_t change = s_change;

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
        }
        play_station(change);
        int retry_ms = s_error[0] != '\0' && s_error != NO_ANSWER ? RETRY_FAILED_MS : RETRY_MS;
        for (int waited = 0; waited < retry_ms && s_change == change; waited += 100) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

void audio_source_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    load_station();
    if (esp_reset_reason() == ESP_RST_POWERON) {
        s_mute = 0;
    }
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
