/* Favorites are only in NVS, to save RAM: the address is in the key u<slot> and the name in n<slot>. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_random.h"
#include "nvs.h"
#include "station_list.h"
#include "stations.h"
#include "texts.h"

#define NVS_NAMESPACE        "radio"
#define NVS_KEY              "station"
#define NVS_KEY_URL          "url"
#define NVS_KEY_NAME         "name"
#define BUILTIN_STATIONS     ((int)(sizeof(s_stations) / sizeof(s_stations[0])))

typedef struct {
    char url[STATION_URL_BYTES];
    char name[STATION_NAME_BYTES];
} custom_station_t;

static SemaphoreHandle_t s_lock;            /* protects s_custom, s_favorites and changes of s_station */
static volatile uint32_t s_favorites;       /* bit mask of the slots in use */
static volatile uint32_t s_list_version;
static custom_station_t s_custom;           /* chosen by address; none if the url is empty */
static volatile int s_station;              /* the chosen one */
static volatile uint32_t s_choice;          /* incremented on every choice, after the other two */
static volatile TickType_t s_choice_time;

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
    for (int slot = 0; slot < MAX_FAVORITES; slot++) {
        if ((s_favorites & (1U << slot)) && n-- == 0) {
            return slot;
        }
    }
    return -1;
}

int station_list_builtin_count(void)
{
    return BUILTIN_STATIONS;
}

int station_list_favorite_count(void)
{
    return __builtin_popcount(s_favorites);
}

static int custom_station(void)
{
    return BUILTIN_STATIONS + station_list_favorite_count();
}

int station_list_count(void)
{
    return custom_station() + (s_custom.url[0] != '\0' ? 1 : 0);
}

uint32_t station_list_version(void)
{
    return s_list_version;
}

/* with s_lock taken */
static void get_url(int station, char url[STATION_URL_BYTES])
{
    if (station < BUILTIN_STATIONS) {
        strlcpy(url, s_stations[station].url, STATION_URL_BYTES);
    } else if (station < custom_station()) {
        favorite_get(favorite_slot(station - BUILTIN_STATIONS), 'u', url, STATION_URL_BYTES);
    } else {
        strlcpy(url, s_custom.url, STATION_URL_BYTES);
    }
}

void station_list_name(int station, char name[STATION_NAME_BYTES])
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (station < BUILTIN_STATIONS) {
        strlcpy(name, s_stations[station].name, STATION_NAME_BYTES);
    } else if (station < custom_station()) {
        favorite_get(favorite_slot(station - BUILTIN_STATIONS), 'n', name, STATION_NAME_BYTES);
    } else {
        strlcpy(name, s_custom.name, STATION_NAME_BYTES);
    }
    xSemaphoreGive(s_lock);
}

int station_list_current(void)
{
    return s_station;
}

void station_list_current_url(char url[STATION_URL_BYTES])
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    get_url(s_station, url);
    xSemaphoreGive(s_lock);
}

uint32_t station_list_choice(void)
{
    return s_choice;
}

TickType_t station_list_choice_time(void)
{
    return s_choice_time;
}

/* with s_lock taken */
static void change_to(int station)
{
    s_choice_time = xTaskGetTickCount();
    s_station = station;
    s_choice++;
}

bool station_list_select(int station)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = station >= 0 && station < station_list_count();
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

bool station_list_select_url(const char *url, const char *name)
{
    static char s_known[STATION_URL_BYTES];    /* protected by s_lock */
    int station = 0;

    if (strncmp(url, "http://", 7) != 0 || url[7] == '\0' || strlen(url) >= STATION_URL_BYTES ||
            name[0] == '\0' || strlen(name) >= STATION_NAME_BYTES) {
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

bool station_list_favorite_add(int station, uint32_t list_version)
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
            slot < MAX_FAVORITES && nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        snprintf(url_key, sizeof(url_key), "u%d", slot);
        snprintf(name_key, sizeof(name_key), "n%d", slot);
        ok = nvs_set_str(nvs, url_key, s_custom.url) == ESP_OK && nvs_set_str(nvs, name_key, s_custom.name) == ESP_OK;
        if (ok) {
            /* the new one may take a slot before the others, which changes their numbers too */
            int current = s_station == station ? slot : favorite_slot(s_station - BUILTIN_STATIONS);
            s_custom.url[0] = '\0';
            s_favorites |= 1U << slot;
            for (int n = 0; s_station >= BUILTIN_STATIONS && n < station_list_favorite_count(); n++) {
                if (favorite_slot(n) == current) {
                    s_station = BUILTIN_STATIONS + n;
                    break;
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

bool station_list_favorite_remove(int station, uint32_t list_version)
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

void station_list_save(uint32_t choice)
{
    nvs_handle_t nvs;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_choice == choice && nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        save_choice(nvs);
        nvs_close(nvs);
    }
    xSemaphoreGive(s_lock);
}

bool station_list_init(void)
{
    nvs_handle_t nvs;
    uint8_t saved = 0;

    s_lock = xSemaphoreCreateMutex();
    strlcpy(s_custom.url, CONFIG_WEBRADIO_EXTRA_STATION_URL, sizeof(s_custom.url));
    strlcpy(s_custom.name, TEXT_EXTRA_STATION, sizeof(s_custom.name));
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        custom_station_t *custom = calloc(1, sizeof(*custom));
        size_t url_len = STATION_URL_BYTES;
        size_t name_len = STATION_NAME_BYTES;
        if (custom != NULL && nvs_get_str(nvs, NVS_KEY_URL, custom->url, &url_len) == ESP_OK &&
                nvs_get_str(nvs, NVS_KEY_NAME, custom->name, &name_len) == ESP_OK) {
            s_custom = *custom;
        }
        free(custom);
        nvs_get_u8(nvs, NVS_KEY, &saved);
        for (int slot = 0; slot < MAX_FAVORITES; slot++) {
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
    s_station = saved < station_list_count() ? saved : 0;
    return s_lock != NULL;
}
