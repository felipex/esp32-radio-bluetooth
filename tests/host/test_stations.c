/* The list of stations and the favorites, with a fake NVS. Including the .c gives access to its state: init() again is
 * the same as restarting the board. */
#include "check.h"
#include "../../main/station_list.c"

static struct {
    char key[16];
    char value[300];
} s_nvs[40];
static int s_locked;
static TickType_t s_now;

static int find(const char *key)
{
    for (int i = 0; i < 40; i++) {
        if (strcmp(s_nvs[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

size_t strlcpy(char *dst, const char *src, size_t size)
{
    snprintf(dst, size, "%s", src);
    return strlen(src);
}

TickType_t xTaskGetTickCount(void) { return s_now; }
uint32_t esp_random(void) { return rand(); }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &s_locked; }
int xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait) { (void)lock; (void)wait; CHECK(s_locked++ == 0); return 1; }
int xSemaphoreGive(SemaphoreHandle_t lock) { (void)lock; CHECK(--s_locked == 0); return 1; }
esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *nvs) { (void)space; *nvs = mode; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t nvs) { (void)nvs; return ESP_OK; }
void nvs_close(nvs_handle_t nvs) { (void)nvs; }

esp_err_t nvs_get_str(nvs_handle_t nvs, const char *key, char *value, size_t *size)
{
    int i = find(key);
    (void)nvs;
    if (i < 0 || (value != NULL && strlen(s_nvs[i].value) >= *size)) {
        return ESP_FAIL;
    }
    if (value != NULL) {
        strcpy(value, s_nvs[i].value);
    }
    *size = strlen(s_nvs[i].value) + 1;
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t nvs, const char *key, const char *value)
{
    int i = find(key) >= 0 ? find(key) : find("");
    CHECK(nvs == NVS_READWRITE && i >= 0 && strlen(key) < 16);
    strcpy(s_nvs[i].key, key);
    strcpy(s_nvs[i].value, value);
    return ESP_OK;
}

esp_err_t nvs_get_u8(nvs_handle_t nvs, const char *key, uint8_t *value)
{
    char text[8];
    size_t size = sizeof(text);
    if (nvs_get_str(nvs, key, text, &size) != ESP_OK) {
        return ESP_FAIL;
    }
    *value = atoi(text);
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t nvs, const char *key, uint8_t value)
{
    char text[8];
    snprintf(text, sizeof(text), "%d", value);
    return nvs_set_str(nvs, key, text);
}

esp_err_t nvs_erase_key(nvs_handle_t nvs, const char *key)
{
    int i = find(key);
    CHECK(nvs == NVS_READWRITE);
    if (i < 0) {
        return ESP_FAIL;
    }
    s_nvs[i].key[0] = '\0';
    return ESP_OK;
}

static void restart(void)
{
    s_station = 0;
    s_favorites = 0;
    memset(&s_custom, 0, sizeof(s_custom));
    CHECK(station_list_init());
}

static const char *name_of(int station)
{
    static char name[STATION_NAME_BYTES];
    station_list_name(station, name);
    return name;
}

static const char *playing(void)
{
    static char url[STATION_URL_BYTES];
    station_list_current_url(url);
    return url;
}

static bool add(const char *n)
{
    char url[40];
    char name[40];
    snprintf(url, sizeof(url), "http://x.example/%s", n);
    snprintf(name, sizeof(name), "Radio %s", n);
    return station_list_select_url(url, name) &&
           station_list_favorite_add(station_list_count() - 1, station_list_version());
}

int main(void)
{
    const int builtin = station_list_builtin_count();
    char text[400];

    restart();
    CHECK(station_list_count() == builtin && station_list_current() == 0);
    CHECK(strcmp(name_of(1), s_stations[1].name) == 0);
    CHECK(!station_list_select(-1) && !station_list_select(builtin) && station_list_choice() == 0);
    s_now = 50;
    CHECK(station_list_select(1) && station_list_choice() == 1 && station_list_choice_time() == 50);
    CHECK(station_list_select(1) && station_list_choice() == 1);    /* the same one: not a change */

    /* only what is known to work is remembered */
    restart();
    CHECK(station_list_current() == 0);
    station_list_select(2);
    station_list_save(station_list_choice() - 1);    /* another one was chosen meanwhile */
    restart();
    CHECK(station_list_current() == 0);
    station_list_select(2);
    station_list_save(station_list_choice());
    restart();
    CHECK(station_list_current() == 2);

    /* addresses */
    CHECK(!station_list_select_url("https://a", "n") && !station_list_select_url("http://", "n"));
    CHECK(!station_list_select_url("http://a b", "n") && !station_list_select_url("http://a", ""));
    memset(text, 'a', sizeof(text));
    memcpy(text, "http://", 7);
    text[STATION_URL_BYTES] = '\0';
    CHECK(!station_list_select_url(text, "n"));
    text[STATION_URL_BYTES - 1] = '\0';
    CHECK(station_list_select_url(text, "a \"b\"\\\n") && strcmp(playing(), text) == 0);
    CHECK(station_list_current() == builtin && strcmp(name_of(builtin), "a  b   ") == 0);
    CHECK(station_list_select_url(s_stations[3].url, "n") && station_list_current() == 3);

    /* favorites: what is playing goes on, whatever its number */
    CHECK(add("a") && add("b") && add("c"));
    CHECK(station_list_favorite_count() == 3 && station_list_count() == builtin + 3);
    uint32_t choice = station_list_choice();
    CHECK(strcmp(playing(), "http://x.example/c") == 0);
    CHECK(!station_list_favorite_remove(builtin, station_list_version() - 1));
    CHECK(!station_list_favorite_remove(0, station_list_version()));
    CHECK(station_list_favorite_remove(builtin, station_list_version()));
    CHECK(strcmp(playing(), "http://x.example/c") == 0 && station_list_current() == builtin + 1);
    CHECK(station_list_favorite_remove(builtin + 1, station_list_version()));    /* the one playing */
    CHECK(strcmp(playing(), "http://x.example/c") == 0 && station_list_count() == builtin + 2);
    CHECK(station_list_choice() == choice);
    restart();
    CHECK(strcmp(playing(), "http://x.example/c") == 0 && strcmp(name_of(builtin), "Radio b") == 0);

    /* the new favorite takes the free slot before the one playing */
    CHECK(station_list_select_url("http://x.example/d", "Radio d") && station_list_select(builtin));
    CHECK(strcmp(playing(), "http://x.example/b") == 0);
    CHECK(station_list_favorite_add(station_list_count() - 1, station_list_version()));
    CHECK(strcmp(playing(), "http://x.example/b") == 0 && strcmp(name_of(station_list_current()), "Radio b") == 0);
    CHECK(station_list_favorite_remove(builtin, station_list_version()));

    /* full: 1 of 10 is in use, and the free slot before it must be used too */
    for (char n[] = "0"; *n < '8'; ++*n) {
        CHECK(add(n));
    }
    CHECK(add("9") && !add("z") && station_list_favorite_count() == MAX_FAVORITES);
    CHECK(strcmp(playing(), "http://x.example/z") == 0);
    restart();
    CHECK(station_list_favorite_count() == MAX_FAVORITES);

    /* at random, the music must never change by itself */
    srand(1);
    for (int i = 0; i < 20000; i++) {
        static char before[STATION_URL_BYTES];
        char n[] = {'A' + rand() % 20, '\0'};
        if (rand() % 4 == 0) {
            CHECK(station_list_select(rand() % station_list_count()));
        } else if (rand() % 3 == 0) {
            snprintf(text, sizeof(text), "http://x.example/%s", n);
            CHECK(station_list_select_url(text, n) && strcmp(playing(), text) == 0);
        }
        strcpy(before, playing());
        int station = rand() % station_list_count();
        if (rand() % 2) {
            station_list_favorite_add(station_list_count() - 1, station_list_version());
        } else {
            station_list_favorite_remove(station, station_list_version());
        }
        CHECK(strcmp(playing(), before) == 0);
        if (rand() % 10 == 0) {
            station_list_save(station_list_choice());
            restart();
            CHECK(strcmp(playing(), before) == 0);
        }
    }
    return 0;
}
