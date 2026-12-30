#include <stdio.h>
#include <stdlib.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "radio.h"
#include "web.h"

#define TAG    "WEB"

extern const char index_html_start[] asm("_binary_index_html_start");

static esp_err_t get_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, index_html_start);
}

/* {"station":0,"state":2} */
static esp_err_t send_status(httpd_req_t *req)
{
    char json[48];

    snprintf(json, sizeof(json), "{\"station\":%d,\"state\":%d}", radio_station(), radio_state());
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

/* one name per line, in the order used by /select */
static esp_err_t get_stations(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    for (int i = 0; i < radio_station_count(); i++) {
        if (httpd_resp_sendstr_chunk(req, radio_station_name(i)) != ESP_OK ||
                httpd_resp_sendstr_chunk(req, "\n") != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t post_select(httpd_req_t *req)
{
    char query[24];
    char value[8];
    char *end;

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
            httpd_query_key_value(query, "station", value, sizeof(value)) == ESP_OK) {
        long station = strtol(value, &end, 10);
        if (end != value && *end == '\0' && radio_select(station)) {
            return send_status(req);
        }
    }
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid station");
}

void web_start(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/",         .method = HTTP_GET,  .handler = get_page},
        {.uri = "/stations", .method = HTTP_GET,  .handler = get_stations},
        {.uri = "/status",   .method = HTTP_GET,  .handler = send_status},
        {.uri = "/select",   .method = HTTP_POST, .handler = post_select},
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
