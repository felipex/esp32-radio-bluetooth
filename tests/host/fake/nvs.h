#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
enum { ESP_OK, ESP_FAIL };
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *nvs);
esp_err_t nvs_get_str(nvs_handle_t nvs, const char *key, char *value, size_t *size);
esp_err_t nvs_set_str(nvs_handle_t nvs, const char *key, const char *value);
esp_err_t nvs_get_u8(nvs_handle_t nvs, const char *key, uint8_t *value);
esp_err_t nvs_set_u8(nvs_handle_t nvs, const char *key, uint8_t value);
esp_err_t nvs_erase_key(nvs_handle_t nvs, const char *key);
esp_err_t nvs_commit(nvs_handle_t nvs);
void nvs_close(nvs_handle_t nvs);
