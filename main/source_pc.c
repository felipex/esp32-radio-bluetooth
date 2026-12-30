/*
 * Audio over Wi-Fi: receives ADPCM frames (44.1 kHz, stereo, see adpcm.h) on a TCP port.
 *
 * The TCP task is the only writer of the stream buffer and the A2DP data callback the only reader.
 * Only whole ADPCM frames are written or read, so dropping audio never corrupts what follows.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "lwip/sockets.h"
#include "adpcm.h"
#include "audio_source.h"

#define TAG                  "AUDIO_NET"
#define BUFFER_BYTES         (48 * 1024)    /* ~1.45 s of ADPCM; at 56 KB the heap nearly ran out */
/* Collected before playback (re)starts, ~1.27 s. The PC sends in real time, so the buffer never grows much
 * beyond this level: this is the longest Wi-Fi stall that goes unnoticed. */
#define PREBUFFER_BYTES      (42 * 1024)
#define FULL_WAIT_MS         (200)          /* wait this long for space before dropping audio */
#define PLAYER_IDLE_MS       (500)          /* no reads for this long: the speaker is not playing */
#define CLIENT_TIMEOUT_S     (10)
#define STATS_INTERVAL_MS    (10000)
#define RX_FRAMES            (6)

static StreamBufferHandle_t s_buffer;
static volatile bool s_client_connected;
static volatile uint32_t s_underruns;
static volatile TickType_t s_last_read;    /* last time the A2DP callback asked for audio */

/* decode the next frame, or return false if there is none to play now */
static bool next_frame(int16_t *pcm)
{
    static bool s_playing = false;
    static uint8_t s_frame[ADPCM_FRAME_BYTES];

    if (s_buffer == NULL) {
        return false;
    }
    size_t available = xStreamBufferBytesAvailable(s_buffer);
    if (!s_playing) {
        /* without a client, play what is left instead of keeping it for the next one */
        s_playing = available >= PREBUFFER_BYTES || (!s_client_connected && available >= ADPCM_FRAME_BYTES);
        if (!s_playing) {
            return false;
        }
    }
    if (available < ADPCM_FRAME_BYTES) {
        s_playing = false;
        if (s_client_connected) {
            s_underruns++;
        }
        return false;
    }
    xStreamBufferReceive(s_buffer, s_frame, ADPCM_FRAME_BYTES, 0);
    adpcm_decode_frame(s_frame, pcm);
    return true;
}

void audio_source_read(uint8_t *data, int32_t len)
{
    static int16_t s_pcm[ADPCM_FRAME_SAMPLES];
    static size_t s_pcm_left = 0;    /* bytes of s_pcm not played yet */

    s_last_read = xTaskGetTickCount();

    while (len > 0) {
        if (s_pcm_left == 0) {
            if (!next_frame(s_pcm)) {
                memset(data, 0, len);
                return;
            }
            s_pcm_left = sizeof(s_pcm);
        }
        size_t n = len < s_pcm_left ? len : s_pcm_left;
        memcpy(data, (uint8_t *)s_pcm + sizeof(s_pcm) - s_pcm_left, n);
        s_pcm_left -= n;
        data += n;
        len -= n;
    }
}

/* returns false if the audio was dropped: buffer still full after waiting, or nobody playing it */
static bool buffer_write(const uint8_t *data, size_t len)
{
    for (int waited = 0; xStreamBufferSpacesAvailable(s_buffer) < len; waited += 10) {
        if (waited >= FULL_WAIT_MS || xTaskGetTickCount() - s_last_read > pdMS_TO_TICKS(PLAYER_IDLE_MS)) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    xStreamBufferSend(s_buffer, data, len, 0);
    return true;
}

static void serve_client(int sock)
{
    static uint8_t s_rx[RX_FRAMES * ADPCM_FRAME_BYTES];
    size_t filled = 0;
    uint32_t received = 0;
    uint32_t dropped = 0;
    TickType_t last_stats = xTaskGetTickCount();

    s_underruns = 0;
    for (;;) {
        int n = recv(sock, s_rx + filled, sizeof(s_rx) - filled, 0);
        if (n <= 0) {
            ESP_LOGI(TAG, "%s", n == 0 ? "client closed the connection" : "client lost");
            return;
        }
        received += n;
        filled += n;

        size_t used = 0;
        for (; filled - used >= ADPCM_FRAME_BYTES; used += ADPCM_FRAME_BYTES) {
            if (!adpcm_frame_is_valid(s_rx + used)) {
                ESP_LOGE(TAG, "unknown audio format, closing; is send_audio.py up to date?");
                return;
            }
            if (!buffer_write(s_rx + used, ADPCM_FRAME_BYTES)) {
                dropped += ADPCM_FRAME_BYTES;
            }
        }
        filled -= used;
        memmove(s_rx, s_rx + used, filled);

        if (xTaskGetTickCount() - last_stats >= pdMS_TO_TICKS(STATS_INTERVAL_MS)) {
            char line[160];
            last_stats = xTaskGetTickCount();
            int line_len = snprintf(line, sizeof(line),
                                    "received %"PRIu32" KB, buffer %u%%, underruns %"PRIu32", dropped %"PRIu32" KB, free heap %"PRIu32" (min %"PRIu32")\n",
                                    received / 1024, (unsigned)(xStreamBufferBytesAvailable(s_buffer) * 100 / BUFFER_BYTES),
                                    s_underruns, dropped / 1024, esp_get_free_heap_size(), esp_get_minimum_free_heap_size());
            ESP_LOGI(TAG, "%.*s", line_len - 1, line);
            /* also shown by send_audio.py, because opening the serial port resets the board */
            send(sock, line, line_len, MSG_DONTWAIT);
        }
    }
}

static void server_task(void *arg)
{
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(CONFIG_EXAMPLE_AUDIO_PORT),
    };
    int reuse = 1;
    int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    if (listener < 0) {
        ESP_LOGE(TAG, "cannot create socket: errno %d", errno);
        vTaskDelete(NULL);
        return;
    }
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(listener, 1) != 0) {
        ESP_LOGE(TAG, "cannot listen on port %d: errno %d", CONFIG_EXAMPLE_AUDIO_PORT, errno);
        close(listener);
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        int sock = accept(listener, NULL, NULL);
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        struct timeval timeout = { .tv_sec = CLIENT_TIMEOUT_S };
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

        ESP_LOGI(TAG, "client connected");
        s_client_connected = true;
        serve_client(sock);
        s_client_connected = false;
        close(sock);
    }
}

void audio_source_start(void)
{
    s_buffer = xStreamBufferCreate(BUFFER_BYTES, 1);
    if (s_buffer == NULL) {
        ESP_LOGE(TAG, "out of memory");
        return;
    }
    ESP_LOGI(TAG, "waiting for send_audio.py on port %d", CONFIG_EXAMPLE_AUDIO_PORT);
    xTaskCreate(server_task, "audioNet", 4096, NULL, 5, NULL);
}
