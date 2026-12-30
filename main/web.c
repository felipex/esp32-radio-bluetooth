#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "audio_stream.h"
#include "bt_events.h"
#include "bt_speaker.h"
#include "radio.h"
#include "station_list.h"
#include "texts.h"
#include "web.h"

#define TAG               "WEB"
#define MIN_FREE_BLOCK    (8 * 1024)

extern const char index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const char index_html_gz_end[] asm("_binary_index_html_gz_end");

/* The Bluetooth stack allocates blocks of 4 KB for the audio, and drops it if there is none: when memory is short, the
 * page waits for the network buffers to be released. */
static void wait_for_memory(void)
{
    for (int i = 0; i < 50 && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) < MIN_FREE_BLOCK; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static esp_err_t get_page(httpd_req_t *req)
{
    wait_for_memory();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, index_html_gz_start, index_html_gz_end - index_html_gz_start);
}

/* Changing something requires this header. Browsers do not let other sites send it, so a page open on
 * the phone cannot control the radio behind the user's back. */
static bool from_our_page(httpd_req_t *req)
{
    return httpd_req_get_hdr_value_len(req, "X-Radio") > 0;
}

/* elapsed is the time of the song in seconds, or -1 if unknown; volume is 0 to 100, or -1 if unknown; builtin and favorites are the number of stations of each kind; list changes when the numbering does */
static esp_err_t send_status(httpd_req_t *req)
{
    char name[STATION_NAME_BYTES];
    char title[RADIO_TITLE_BYTES];
    char json[STATION_NAME_BYTES + RADIO_TITLE_BYTES + 285];
    wait_for_memory();
    int station = station_list_current();

    station_list_name(station, name);
    int elapsed = radio_title(title);
    snprintf(json, sizeof(json), "{\"station\":%d,\"state\":%d,\"muted\":%d,\"list\":%"PRIu32",\"builtin\":%d,\"favorites\":%d,\"volume\":%d,\"name\":\"%s\",\"title\":\"%s\",\"elapsed\":%d,\"error\":\"%s\"}",
             station, radio_state(), audio_stream_muted(), station_list_version(), station_list_builtin_count(), station_list_favorite_count(), bt_speaker_volume(), name, title, elapsed, radio_error_text(radio_error()));
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t get_url(httpd_req_t *req)
{
    char url[STATION_URL_BYTES];

    station_list_current_url(url);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, url);
}

/* one name per line, in the order used by /select */
static esp_err_t get_stations(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    for (int i = 0; i < station_list_count(); i++) {
        char name[STATION_NAME_BYTES];
        station_list_name(i, name);
        if (httpd_resp_sendstr_chunk(req, name) != ESP_OK ||
                httpd_resp_sendstr_chunk(req, "\n") != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}

/* a number in the query string; false if it is missing or malformed */
static bool query_number(httpd_req_t *req, const char *key, long *number)
{
    char query[48];
    char value[12];
    char *end;

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
            httpd_query_key_value(query, key, value, sizeof(value)) != ESP_OK) {
        return false;
    }
    *number = strtol(value, &end, 10);
    return end != value && *end == '\0';
}

static esp_err_t post_select(httpd_req_t *req)
{
    long station;

    if (from_our_page(req) && query_number(req, "station", &station) && radio_select(station)) {
        return send_status(req);
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid station");
}

static esp_err_t post_mute(httpd_req_t *req)
{
    long on;

    if (from_our_page(req) && query_number(req, "on", &on) && (on == 0 || on == 1)) {
        audio_stream_mute(on);
        return send_status(req);
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "on must be 0 or 1");
}

static esp_err_t post_volume(httpd_req_t *req)
{
    long percent;

    if (from_our_page(req) && query_number(req, "percent", &percent) && bt_speaker_set_volume(percent)) {
        audio_stream_mute(false);
        return httpd_resp_send(req, NULL, 0);
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid volume or no speaker");
}

/* user_ctx is station_list_favorite_add or station_list_favorite_remove */
static esp_err_t post_favorite(httpd_req_t *req)
{
    bool (*action)(int, uint32_t) = req->user_ctx;
    long station;
    long list;

    if (from_our_page(req) && query_number(req, "station", &station) && query_number(req, "list", &list) &&
            action(station, list)) {
        ESP_LOGI(TAG, "favorites: %d, stack left %u", station_list_favorite_count(), (unsigned)uxTaskGetStackHighWaterMark(NULL));
        return send_status(req);
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "list full or changed");
}

/* the body has two lines: address and name */
static esp_err_t post_play(httpd_req_t *req)
{
    char body[STATION_URL_BYTES + STATION_NAME_BYTES];
    size_t got = 0;

    if (from_our_page(req) && req->content_len < sizeof(body)) {
        while (got < req->content_len) {
            int n = httpd_req_recv(req, body + got, req->content_len - got);
            if (n <= 0) {
                return ESP_FAIL;
            }
            got += n;
        }
        body[got] = '\0';
        char *name = strchr(body, '\n');
        if (name != NULL) {
            *name++ = '\0';
            if (radio_play_url(body, name)) {
                return send_status(req);
            }
        }
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid address or name");
}

static esp_err_t get_log(httpd_req_t *req)
{
    char line[128];

    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    for (int i = 0; bt_events_line(i, line, sizeof(line)) > 0; i++) {
        if (httpd_resp_sendstr_chunk(req, line) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}

void web_start(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/",         .method = HTTP_GET,  .handler = get_page},
        {.uri = "/stations", .method = HTTP_GET,  .handler = get_stations},
        {.uri = "/status",   .method = HTTP_GET,  .handler = send_status},
        {.uri = "/url",      .method = HTTP_GET,  .handler = get_url},
        {.uri = "/log",      .method = HTTP_GET,  .handler = get_log},
        {.uri = "/select",   .method = HTTP_POST, .handler = post_select},
        {.uri = "/mute",     .method = HTTP_POST, .handler = post_mute},
        {.uri = "/volume",   .method = HTTP_POST, .handler = post_volume},
        {.uri = "/play",     .method = HTTP_POST, .handler = post_play},
        {.uri = "/favorite", .method = HTTP_POST, .handler = post_favorite, .user_ctx = station_list_favorite_add},
        {.uri = "/unfavorite", .method = HTTP_POST, .handler = post_favorite, .user_ctx = station_list_favorite_remove},
    };
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server;

    /* RAM is scarce: few connections, and the oldest one gives way to a new one */
    cfg.max_open_sockets = 2;
    cfg.backlog_conn = 2;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = sizeof(routes) / sizeof(routes[0]);
    cfg.task_priority = 4;    /* below the radio */

    esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot start: %s", esp_err_to_name(err));
        return;
    }
    for (int i = 0; i < cfg.max_uri_handlers; i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
}
