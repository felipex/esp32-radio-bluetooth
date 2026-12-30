/* Plays audio on a Bluetooth speaker (A2DP source, Classic Bluetooth), and reconnects to it by itself.
 *
 * Needs, in sdkconfig: Bluedroid, Classic Bluetooth and A2DP. See the first lines of sdkconfig.defaults. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BT_SPEAKER_PAIRING_FAILED,
    BT_SPEAKER_LINK_UP,               /* there is a radio link, not yet an audio connection */
    BT_SPEAKER_NO_ANSWER,
    BT_SPEAKER_LINK_LOST,
    BT_SPEAKER_CLOSED_BY_SPEAKER,
    BT_SPEAKER_TURNING_OFF,           /* closed by the speaker, which is turning off or has no resources */
    BT_SPEAKER_LINK_CLOSED,           /* for any other reason */
    BT_SPEAKER_CONNECTED,
    BT_SPEAKER_DISCONNECTED,
    BT_SPEAKER_ATTEMPT_TIMEOUT,
    BT_SPEAKER_NOT_READY,
    BT_SPEAKER_STARTED,               /* the audio */
    BT_SPEAKER_START_REFUSED,
    BT_SPEAKER_START_TIMEOUT,
    BT_SPEAKER_SUSPENDED,             /* by the speaker; it is started again */
    BT_SPEAKER_STALLED,               /* the stack stopped asking for audio; it is started again */
    BT_SPEAKER_RECONNECTING,          /* after too many failures to start */
    BT_SPEAKER_STUCK,                 /* Bluetooth stopped working, and only a restart of the board brings it back */
} bt_speaker_event_t;

typedef struct {
    const char *local_name;    /* how the speaker sees the board */
    const char *peer_addr;     /* "aa:bb:cc:dd:ee:ff"; if empty, the speaker is searched for by name */
    const char *peer_name;     /* exact; used only without an address */
    bool ssp;                  /* Secure Simple Pairing; otherwise, only pairing with a PIN */

    /* Fill data with 16-bit stereo PCM at 44.1 kHz. Called from the Bluetooth stack: it must not block, and has a small
     * stack (CONFIG_BT_BTC_TASK_STACK_SIZE). */
    void (*read_pcm)(uint8_t *data, int32_t len);

    /* May be NULL. code is the reason given by the Bluetooth stack, or 0. Called from more than one task: it must not
     * block. */
    void (*on_event)(bt_speaker_event_t event, int code);
} bt_speaker_config_t;

/* Start the Bluetooth stack. NVS must be initialized, and the strings of cfg must remain valid. Returns false if it
 * fails; then only a restart of the board allows another attempt. */
bool bt_speaker_init(const bt_speaker_config_t *cfg);

/* start connecting to the speaker, after bt_speaker_init() */
void bt_speaker_start(void);

/* 0 to 100, or -1 if the speaker is not connected or does not report it */
int bt_speaker_volume(void);

/* returns false if the volume cannot be changed now; the speaker may round it to its own steps */
bool bt_speaker_set_volume(int percent);
