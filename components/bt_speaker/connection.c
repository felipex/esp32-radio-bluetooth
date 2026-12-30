/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

/* Connection to the speaker: search, pairing, reconnection, and start of the audio. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "esp_a2dp_api.h"
#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "bt_app_core.h"
#include "bt_speaker.h"
#include "codec.h"
#include "volume.h"

/* log tags */
#define BT_AV_TAG             "BT_AV"

/* connection timing, in heart beats of 1 s */
#define HEART_BEAT_MS            (1000)
/* The board either calls the speaker (~5 s) or waits for its call, never both: when the calls crossed, the stack
 * lost track of the link and every later attempt failed with "Conn Exists". */
#define FIRST_WAIT               (3)
#define RETRY_WAIT               (6)
#define INCOMING_WAIT            (10)    /* the speaker has called: let it finish */
#define MAX_SILENT_FAILURES      (3)     /* attempts that failed without using the radio: the stack is stuck */
#define CONNECT_TIMEOUT          (20)
#define MEDIA_CHECK_WAIT         (3)
#define MEDIA_START_TIMEOUT      (5)
#define MEDIA_STALL_TIMEOUT_MS   (5000)
#define MAX_MEDIA_FAILURES       (4)     /* then the connection is made again */

enum {
    BT_APP_STACK_UP_EVT   = 0x0000,    /* event for stack up */
    BT_APP_HEART_BEAT_EVT = 0xff00,    /* event for heart beat */
    BT_APP_LINK_UP_EVT    = 0xff01,    /* there is a radio link, not yet an audio connection */
};

/* A2DP global states */
enum {
    APP_AV_STATE_IDLE,
    APP_AV_STATE_DISCOVERING,
    APP_AV_STATE_DISCOVERED,
    APP_AV_STATE_UNCONNECTED,
    APP_AV_STATE_CONNECTING,
    APP_AV_STATE_CONNECTED,
};

/* sub states of APP_AV_STATE_CONNECTED */
enum {
    APP_AV_MEDIA_STATE_IDLE,
    APP_AV_MEDIA_STATE_STARTING,
    APP_AV_MEDIA_STATE_STARTED,
};

/*********************************
 * STATIC FUNCTION DECLARATIONS
 ********************************/

/* handler for bluetooth stack enabled events */
static void bt_av_hdl_stack_evt(uint16_t event, void *p_param);

/* GAP callback function */
static void bt_app_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param);

/* callback function for A2DP source */
static void bt_app_a2d_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param);

/* callback function for A2DP source audio data stream */
static int32_t bt_app_a2d_data_cb(uint8_t *data, int32_t len);

/* handler for heart beat timer */
static void bt_app_a2d_heart_beat(TimerHandle_t arg);

/* A2DP application state machine */
static void bt_app_av_sm_hdlr(uint16_t event, void *param);

/* utils for transfer BLuetooth Deveice Address into string form */
static char *bda2str(esp_bd_addr_t bda, char *str, size_t size);

/* state changes that also set the timing and whether the speaker can call us */
static void enter_unconnected(int wait);
static void enter_connected(void);

/* A2DP application state machine handler for each state */
static void bt_app_av_state_unconnected_hdlr(uint16_t event, void *param);
static void bt_app_av_state_connecting_hdlr(uint16_t event, void *param);
static void bt_app_av_state_connected_hdlr(uint16_t event, void *param);

/*********************************
 * STATIC VARIABLE DEFINITIONS
 ********************************/

static esp_bd_addr_t s_peer_bda = {0};                        /* Bluetooth Device Address of peer device*/
static uint8_t s_peer_bdname[ESP_BT_GAP_MAX_BDNAME_LEN + 1];  /* Bluetooth Device Name of peer device*/
static int s_a2d_state = APP_AV_STATE_IDLE;                   /* A2DP global state */
static int s_media_state = APP_AV_MEDIA_STATE_IDLE;           /* sub states of APP_AV_STATE_CONNECTED */
static int s_wait = 0;                                        /* heart beats left until the next action in the current state */
static int s_silent_failures = 0;
static volatile uint32_t s_link_events;                       /* links opened, closed or not answered */
static uint32_t s_link_events_before;                         /* the same, when the last attempt started */
static int s_media_failures = 0;                              /* attempts to start the music, since it last played */
static TickType_t s_media_start;
static volatile TickType_t s_last_data;                       /* when the stack last asked for audio */
static TimerHandle_t s_tmr;                                   /* handle of heart beat timer */

static bt_speaker_config_t s_cfg;

/*********************************
 * STATIC FUNCTION DEFINITIONS
 ********************************/

static char *bda2str(esp_bd_addr_t bda, char *str, size_t size)
{
    if (bda == NULL || str == NULL || size < 18) {
        return NULL;
    }

    sprintf(str, "%02x:%02x:%02x:%02x:%02x:%02x",
            bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
    return str;
}

/* parse "aa:bb:cc:dd:ee:ff" into a Bluetooth Device Address */
static bool str2bda(const char *str, esp_bd_addr_t bda)
{
    unsigned int b[ESP_BD_ADDR_LEN];
    char extra;

    if (sscanf(str, "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &extra) != ESP_BD_ADDR_LEN) {
        return false;
    }
    for (int i = 0; i < ESP_BD_ADDR_LEN; i++) {
        bda[i] = (uint8_t)b[i];
    }
    return true;
}

static void notify(bt_speaker_event_t event, int code)
{
    if (s_cfg.on_event != NULL) {
        s_cfg.on_event(event, code);
    }
}

/* the board accepts connections, but only from the chosen speaker */
static bool is_peer(const uint8_t *bda)
{
    return memcmp(bda, s_peer_bda, ESP_BD_ADDR_LEN) == 0;
}

static bool get_name_from_eir(uint8_t *eir, uint8_t *bdname, uint8_t *bdname_len)
{
    uint8_t *rmt_bdname = NULL;
    uint8_t rmt_bdname_len = 0;

    if (!eir) {
        return false;
    }

    /* get complete or short local name from eir data */
    rmt_bdname = esp_bt_gap_resolve_eir_data(eir, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &rmt_bdname_len);
    if (!rmt_bdname) {
        rmt_bdname = esp_bt_gap_resolve_eir_data(eir, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &rmt_bdname_len);
    }

    if (rmt_bdname) {
        if (rmt_bdname_len > ESP_BT_GAP_MAX_BDNAME_LEN) {
            rmt_bdname_len = ESP_BT_GAP_MAX_BDNAME_LEN;
        }

        if (bdname) {
            memcpy(bdname, rmt_bdname, rmt_bdname_len);
            bdname[rmt_bdname_len] = '\0';
        }
        if (bdname_len) {
            *bdname_len = rmt_bdname_len;
        }
        return true;
    }

    return false;
}

static void filter_inquiry_scan_result(esp_bt_gap_cb_param_t *param)
{
    char bda_str[18];
    uint32_t cod = 0;     /* class of device */
    int32_t rssi = -129;  /* invalid value */
    uint8_t *eir = NULL;
    uint8_t bdname[ESP_BT_GAP_MAX_BDNAME_LEN + 1] = {0};
    esp_bt_gap_dev_prop_t *p;

    /* handle the discovery results */
    bda2str(param->disc_res.bda, bda_str, sizeof(bda_str));
    for (int i = 0; i < param->disc_res.num_prop; i++) {
        p = param->disc_res.prop + i;
        switch (p->type) {
        case ESP_BT_GAP_DEV_PROP_COD:
            cod = *(uint32_t *)(p->val);
            break;
        case ESP_BT_GAP_DEV_PROP_RSSI:
            rssi = *(int8_t *)(p->val);
            break;
        case ESP_BT_GAP_DEV_PROP_EIR:
            eir = (uint8_t *)(p->val);
            break;
        case ESP_BT_GAP_DEV_PROP_BDNAME: {
            int name_len = p->len < ESP_BT_GAP_MAX_BDNAME_LEN ? p->len : ESP_BT_GAP_MAX_BDNAME_LEN;
            memcpy(bdname, p->val, name_len);
            bdname[name_len] = '\0';
            break;
        }
        default:
            break;
        }
    }

    /* the name usually comes in the EIR; keep the BDNAME property as fallback */
    get_name_from_eir(eir, bdname, NULL);
    ESP_LOGI(BT_AV_TAG, "Nearby device: MAC %s, name \"%s\", RSSI %"PRId32", COD 0x%"PRIx32,
             bda_str, bdname[0] ? (char *)bdname : "(unknown)", rssi, cod);

    /* search for device with MAJOR service class as "rendering" in COD */
    if (!esp_bt_gap_is_valid_cod(cod) ||
            !(esp_bt_gap_get_cod_srvc(cod) & ESP_BT_COD_SRVC_RENDERING)) {
        return;
    }

    /* search for target device in its Extended Inqury Response */
    if (eir) {
        get_name_from_eir(eir, s_peer_bdname, NULL);
        if (strcmp((char *)s_peer_bdname, s_cfg.peer_name) == 0) {
            ESP_LOGI(BT_AV_TAG, "Found a target device, address %s, name %s", bda_str, s_peer_bdname);
            s_a2d_state = APP_AV_STATE_DISCOVERED;
            memcpy(s_peer_bda, param->disc_res.bda, ESP_BD_ADDR_LEN);
            ESP_LOGI(BT_AV_TAG, "Cancel device discovery ...");
            esp_bt_gap_cancel_discovery();
        }
    }
}

static void bt_app_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    /* when device discovered a result, this event comes */
    case ESP_BT_GAP_DISC_RES_EVT: {
        if (s_a2d_state == APP_AV_STATE_DISCOVERING) {
            filter_inquiry_scan_result(param);
        }
        break;
    }
    /* when discovery state changed, this event comes */
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT: {
        if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
            if (s_a2d_state == APP_AV_STATE_DISCOVERED) {
                s_wait = CONNECT_TIMEOUT;
                s_a2d_state = APP_AV_STATE_CONNECTING;
                ESP_LOGI(BT_AV_TAG, "Device discovery stopped.");
                ESP_LOGI(BT_AV_TAG, "a2dp connecting to peer: %s", s_peer_bdname);
                /* connect source to peer device specified by Bluetooth Device Address */
                esp_a2d_source_connect(s_peer_bda);
            } else {
                /* not discovered, continue to discover */
                ESP_LOGI(BT_AV_TAG, "Device discovery failed, continue to discover...");
                esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
            }
        } else if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STARTED) {
            ESP_LOGI(BT_AV_TAG, "Discovery started.");
        }
        break;
    }
    /* when authentication completed, this event comes */
    case ESP_BT_GAP_AUTH_CMPL_EVT: {
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(BT_AV_TAG, "authentication success: %s", param->auth_cmpl.device_name);
            ESP_LOG_BUFFER_HEX(BT_AV_TAG, param->auth_cmpl.bda, ESP_BD_ADDR_LEN);
        } else {
            ESP_LOGE(BT_AV_TAG, "authentication failed, status: %d", param->auth_cmpl.stat);
            notify(BT_SPEAKER_PAIRING_FAILED, param->auth_cmpl.stat);
        }
        break;
    }
    /* when Legacy Pairing pin code requested, this event comes */
    case ESP_BT_GAP_PIN_REQ_EVT: {
        ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_PIN_REQ_EVT min_16_digit: %d", param->pin_req.min_16_digit);
        if (!is_peer(param->pin_req.bda)) {
            esp_bt_gap_pin_reply(param->pin_req.bda, false, 0, NULL);
        } else if (param->pin_req.min_16_digit) {
            ESP_LOGI(BT_AV_TAG, "Input pin code: 0000 0000 0000 0000");
            esp_bt_pin_code_t pin_code = {0};
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 16, pin_code);
        } else {
            ESP_LOGI(BT_AV_TAG, "Input pin code: 1234");
            esp_bt_pin_code_t pin_code;
            pin_code[0] = '1';
            pin_code[1] = '2';
            pin_code[2] = '3';
            pin_code[3] = '4';
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin_code);
        }
        break;
    }

    /* when Security Simple Pairing user confirmation requested, this event comes */
    case ESP_BT_GAP_CFM_REQ_EVT:
        ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_CFM_REQ_EVT Please compare the numeric value: %06"PRIu32, param->cfm_req.num_val);
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, is_peer(param->cfm_req.bda));
        break;
    /* when Security Simple Pairing passkey notified, this event comes */
    case ESP_BT_GAP_KEY_NOTIF_EVT:
        ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_KEY_NOTIF_EVT passkey: %06"PRIu32, param->key_notif.passkey);
        break;
    /* when Security Simple Pairing passkey requested, this event comes */
    case ESP_BT_GAP_KEY_REQ_EVT:
        ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_KEY_REQ_EVT Please enter passkey!");
        break;

    case ESP_BT_GAP_ACL_CONN_CMPL_STAT_EVT:
        s_link_events++;
        ESP_LOGI(BT_AV_TAG, "link: status 0x%x", param->acl_conn_cmpl_stat.stat);
        if (param->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_SUCCESS ||
                param->acl_conn_cmpl_stat.stat == ESP_BT_STATUS_HCI_SUCCESS) {
            notify(BT_SPEAKER_LINK_UP, 0);
            bt_app_work_dispatch(bt_app_av_sm_hdlr, BT_APP_LINK_UP_EVT, NULL, 0, NULL, NULL);
        } else {
            notify(BT_SPEAKER_NO_ANSWER, param->acl_conn_cmpl_stat.stat);
        }
        break;
    case ESP_BT_GAP_ACL_DISCONN_CMPL_STAT_EVT:
        s_link_events++;
        ESP_LOGI(BT_AV_TAG, "link closed: reason 0x%x", param->acl_disconn_cmpl_stat.reason);
        switch (param->acl_disconn_cmpl_stat.reason) {
        case ESP_BT_STATUS_HCI_CONNECTION_TOUT:
            notify(BT_SPEAKER_LINK_LOST, param->acl_disconn_cmpl_stat.reason);
            break;
        case ESP_BT_STATUS_HCI_PEER_USER:
            notify(BT_SPEAKER_CLOSED_BY_SPEAKER, param->acl_disconn_cmpl_stat.reason);
            break;
        case ESP_BT_STATUS_HCI_PEER_LOW_RESOURCES:
        case ESP_BT_STATUS_HCI_PEER_POWER_OFF:
            notify(BT_SPEAKER_TURNING_OFF, param->acl_disconn_cmpl_stat.reason);
            break;
        default:
            notify(BT_SPEAKER_LINK_CLOSED, param->acl_disconn_cmpl_stat.reason);
            break;
        }
        break;

    /* when GAP mode changed, this event comes */
    case ESP_BT_GAP_MODE_CHG_EVT:
        ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_MODE_CHG_EVT mode: %d", param->mode_chg.mode);
        break;
    case ESP_BT_GAP_GET_DEV_NAME_CMPL_EVT:
        if (param->get_dev_name_cmpl.status == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_GET_DEV_NAME_CMPL_EVT device name: %s", param->get_dev_name_cmpl.name);
        } else {
            ESP_LOGI(BT_AV_TAG, "ESP_BT_GAP_GET_DEV_NAME_CMPL_EVT failed, state: %d", param->get_dev_name_cmpl.status);
        }
        break;
    /* other */
    default: {
        ESP_LOGI(BT_AV_TAG, "event: %d", event);
        break;
    }
    }

    return;
}

static void bt_av_hdl_stack_evt(uint16_t event, void *p_param)
{
    ESP_LOGD(BT_AV_TAG, "%s event: %d", __func__, event);

    switch (event) {
    /* when stack up worked, this event comes */
    case BT_APP_STACK_UP_EVT: {
        esp_bt_gap_set_device_name(s_cfg.local_name);
        esp_bt_gap_register_callback(bt_app_gap_cb);

        volume_init();

        esp_a2d_source_init();
        esp_a2d_register_callback(&bt_app_a2d_cb);
        esp_a2d_source_register_data_callback(bt_app_a2d_data_cb);

        /* not connectable until there is a target: see enter_unconnected() */
        esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        esp_bt_gap_get_device_name();

        if (str2bda(s_cfg.peer_addr, s_peer_bda)) {
            ESP_LOGI(BT_AV_TAG, "Target address set to %s, skipping device discovery", s_cfg.peer_addr);
            enter_unconnected(FIRST_WAIT);
        } else {
            if (s_cfg.peer_addr[0] != '\0') {
                ESP_LOGE(BT_AV_TAG, "Invalid target address \"%s\", searching by name", s_cfg.peer_addr);
            }
            ESP_LOGI(BT_AV_TAG, "Starting device discovery...");
            s_a2d_state = APP_AV_STATE_DISCOVERING;
            esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
        }

        /* create and start heart beat timer */
        do {
            int tmr_id = 0;
            s_tmr = xTimerCreate("connTmr", pdMS_TO_TICKS(HEART_BEAT_MS),
                                 pdTRUE, (void *) &tmr_id, bt_app_a2d_heart_beat);
            xTimerStart(s_tmr, portMAX_DELAY);
        } while (0);
        break;
    }
    /* other */
    default: {
        ESP_LOGE(BT_AV_TAG, "%s unhandled event: %d", __func__, event);
        break;
    }
    }
}

static void bt_app_a2d_cb(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param)
{
    bt_app_work_dispatch(bt_app_av_sm_hdlr, event, param, sizeof(esp_a2d_cb_param_t), NULL, NULL);
}

static int32_t bt_app_a2d_data_cb(uint8_t *data, int32_t len)
{
    if (data == NULL || len < 0) {
        return 0;
    }
    s_last_data = xTaskGetTickCount();
    s_cfg.read_pcm(data, len);
    return len;
}

static void bt_app_a2d_heart_beat(TimerHandle_t arg)
{
    bt_app_work_dispatch(bt_app_av_sm_hdlr, BT_APP_HEART_BEAT_EVT, NULL, 0, NULL, NULL);
}

static void bt_app_av_sm_hdlr(uint16_t event, void *param)
{
    if (event != BT_APP_HEART_BEAT_EVT) {
        ESP_LOGI(BT_AV_TAG, "%s state: %d, event: 0x%x", __func__, s_a2d_state, event);
    }

    if (event == BT_APP_LINK_UP_EVT) {
        if (s_a2d_state == APP_AV_STATE_UNCONNECTED) {
            s_wait = INCOMING_WAIT;
        }
        return;
    }

    /* select handler according to different states */
    switch (s_a2d_state) {
    case APP_AV_STATE_DISCOVERING:
    case APP_AV_STATE_DISCOVERED:
        break;
    case APP_AV_STATE_UNCONNECTED:
        bt_app_av_state_unconnected_hdlr(event, param);
        break;
    case APP_AV_STATE_CONNECTING:
        bt_app_av_state_connecting_hdlr(event, param);
        break;
    case APP_AV_STATE_CONNECTED:
        bt_app_av_state_connected_hdlr(event, param);
        break;
    default:
        ESP_LOGE(BT_AV_TAG, "%s invalid state: %d", __func__, s_a2d_state);
        break;
    }
}

static void enter_unconnected(int wait)
{
    s_wait = wait;
    s_a2d_state = APP_AV_STATE_UNCONNECTED;
    /* many speakers call the last device when they are turned on or lose the link */
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
}

static void enter_connected(void)
{
    ESP_LOGI(BT_AV_TAG, "a2dp connected");
    notify(BT_SPEAKER_CONNECTED, 0);
    s_a2d_state = APP_AV_STATE_CONNECTED;
    s_media_state = APP_AV_MEDIA_STATE_IDLE;
    s_media_failures = 0;
    s_silent_failures = 0;
    s_wait = 1;
    esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
}

/* A stack that is stuck fails at once, without a page timeout or any other event of the link. Only a restart of the
 * Bluetooth controller clears it, and restarting the board, which is left to the application, is the simplest way. */
static void attempt_failed(void)
{
    if (s_link_events != s_link_events_before) {
        s_silent_failures = 0;
    } else if (++s_silent_failures >= MAX_SILENT_FAILURES) {
        ESP_LOGE(BT_AV_TAG, "Bluetooth is stuck");
        s_silent_failures = 0;
        notify(BT_SPEAKER_STUCK, 0);
    }
    enter_unconnected(RETRY_WAIT);
}

/* the connection may have been started by either side */
static void connection_state_changed(esp_a2d_cb_param_t *a2d)
{
    switch (a2d->conn_stat.state) {
    case ESP_A2D_CONNECTION_STATE_CONNECTED:
        if (is_peer(a2d->conn_stat.remote_bda)) {
            enter_connected();
        } else {
            ESP_LOGW(BT_AV_TAG, "connection from another device refused");
            esp_a2d_source_disconnect(a2d->conn_stat.remote_bda);
        }
        break;
    case ESP_A2D_CONNECTION_STATE_CONNECTING:
        if (s_a2d_state == APP_AV_STATE_UNCONNECTED) {
            s_link_events_before = s_link_events - 1;    /* started by the speaker, so there is a link */
        }
        s_wait = CONNECT_TIMEOUT;
        s_a2d_state = APP_AV_STATE_CONNECTING;
        break;
    case ESP_A2D_CONNECTION_STATE_DISCONNECTED:
        if (s_a2d_state == APP_AV_STATE_CONNECTING) {
            attempt_failed();
        }
        break;
    default:
        break;
    }
}

static void bt_app_av_state_unconnected_hdlr(uint16_t event, void *param)
{
    esp_a2d_cb_param_t *a2d = NULL;
    /* handle the events of interest in unconnected state */
    switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT:
        connection_state_changed((esp_a2d_cb_param_t *)param);
        break;
    case ESP_A2D_PROF_STATE_EVT:
    case ESP_A2D_AUDIO_STATE_EVT:
    case ESP_A2D_AUDIO_CFG_EVT:
    case ESP_A2D_MEDIA_CTRL_ACK_EVT:
    case ESP_A2D_SEP_REG_STATE_EVT:
        break;
    case BT_APP_HEART_BEAT_EVT: {
        uint8_t *bda = s_peer_bda;
        if (--s_wait > 0) {
            break;
        }
        ESP_LOGI(BT_AV_TAG, "a2dp connecting to peer: %02x:%02x:%02x:%02x:%02x:%02x",
                 bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
        s_wait = CONNECT_TIMEOUT;
        s_a2d_state = APP_AV_STATE_CONNECTING;
        s_link_events_before = s_link_events;
        esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        esp_a2d_source_connect(s_peer_bda);
        break;
    }
    case ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        ESP_LOGI(BT_AV_TAG, "%s, delay value: %u * 1/10 ms", __func__, a2d->a2d_report_delay_value_stat.delay_value);
        break;
    }
    default: {
        ESP_LOGE(BT_AV_TAG, "%s unhandled event: %d", __func__, event);
        break;
    }
    }
}

static void bt_app_av_state_connecting_hdlr(uint16_t event, void *param)
{
    esp_a2d_cb_param_t *a2d = NULL;

    /* handle the events of interest in connecting state */
    switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT:
        connection_state_changed((esp_a2d_cb_param_t *)param);
        break;
    case ESP_A2D_SEP_REG_STATE_EVT:
    case ESP_A2D_AUDIO_STATE_EVT:
    case ESP_A2D_AUDIO_CFG_EVT:
    case ESP_A2D_MEDIA_CTRL_ACK_EVT:
    case ESP_A2D_REPORT_SNK_ALL_CODEC_CAPS_EVT:
        break;
    case BT_APP_HEART_BEAT_EVT:
        if (--s_wait <= 0) {
            notify(BT_SPEAKER_ATTEMPT_TIMEOUT, 0);
            attempt_failed();
        }
        break;
    case ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        ESP_LOGI(BT_AV_TAG, "%s, delay value: %u * 1/10 ms", __func__, a2d->a2d_report_delay_value_stat.delay_value);
        break;
    }
    default:
        ESP_LOGE(BT_AV_TAG, "%s unhandled event: %d", __func__, event);
        break;
    }
}

/* the music did not start or stopped: try again, and in the last resort make the connection again */
static void media_failed(bt_speaker_event_t what, int code)
{
    ESP_LOGW(BT_AV_TAG, "a2dp media failed (%d)", code);
    notify(what, code);
    s_media_state = APP_AV_MEDIA_STATE_IDLE;
    s_wait = MEDIA_CHECK_WAIT;
    if (++s_media_failures >= MAX_MEDIA_FAILURES) {
        s_media_failures = 0;
        s_wait = CONNECT_TIMEOUT;    /* for the disconnection, which arrives as an event */
        notify(BT_SPEAKER_RECONNECTING, 0);
        esp_a2d_source_disconnect(s_peer_bda);
    }
}

static void bt_app_av_media_proc(uint16_t event, void *param)
{
    esp_a2d_cb_param_t *a2d = (esp_a2d_cb_param_t *)(param);
    bool heart_beat = event == BT_APP_HEART_BEAT_EVT;
    bool success = !heart_beat && a2d->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS;

    switch (s_media_state) {
    case APP_AV_MEDIA_STATE_IDLE:
        if (heart_beat && --s_wait <= 0) {
            s_wait = MEDIA_CHECK_WAIT;
            esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
        } else if (!heart_beat && a2d->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY) {
            if (success) {
                ESP_LOGI(BT_AV_TAG, "a2dp media ready, starting ...");
                s_media_state = APP_AV_MEDIA_STATE_STARTING;
                s_wait = MEDIA_START_TIMEOUT;
                esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
            } else {
                media_failed(BT_SPEAKER_NOT_READY, a2d->media_ctrl_stat.status);
            }
        }
        break;
    case APP_AV_MEDIA_STATE_STARTING:
        if (heart_beat) {
            if (--s_wait <= 0) {
                media_failed(BT_SPEAKER_START_TIMEOUT, 0);
            }
        } else if (a2d->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_START) {
            if (success) {
                ESP_LOGI(BT_AV_TAG, "a2dp media start successfully.");
                notify(BT_SPEAKER_STARTED, 0);
                s_media_state = APP_AV_MEDIA_STATE_STARTED;
                s_media_start = s_last_data = xTaskGetTickCount();
            } else {
                media_failed(BT_SPEAKER_START_REFUSED, a2d->media_ctrl_stat.status);
            }
        }
        break;
    case APP_AV_MEDIA_STATE_STARTED: {
        /* s_last_data is read first: the stack updates it in another task */
        TickType_t last_data = s_last_data;
        if (xTaskGetTickCount() - last_data > pdMS_TO_TICKS(MEDIA_STALL_TIMEOUT_MS)) {
            media_failed(BT_SPEAKER_STALLED, 0);
        } else if (last_data != s_media_start) {
            s_media_failures = 0;    /* audio was requested since the start */
        }
        break;
    }
    default:
        break;
    }
}

static void bt_app_av_state_connected_hdlr(uint16_t event, void *param)
{
    esp_a2d_cb_param_t *a2d = NULL;

    /* handle the events of interest in connected state */
    switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        if (a2d->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED && is_peer(a2d->conn_stat.remote_bda)) {
            ESP_LOGI(BT_AV_TAG, "a2dp disconnected");
            notify(BT_SPEAKER_DISCONNECTED, 0);
            enter_unconnected(RETRY_WAIT);
        }
        break;
    }
    case ESP_A2D_AUDIO_STATE_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        if (a2d->audio_stat.state != ESP_A2D_AUDIO_STATE_STARTED && s_media_state == APP_AV_MEDIA_STATE_STARTED) {
            /* stream suspended by the peer: started again after a while */
            notify(BT_SPEAKER_SUSPENDED, 0);
            s_wait = MEDIA_CHECK_WAIT;
            ESP_LOGI(BT_AV_TAG, "a2dp media suspended by peer");
            s_media_state = APP_AV_MEDIA_STATE_IDLE;
        }
        break;
    }
    case ESP_A2D_AUDIO_CFG_EVT:
        // not supposed to occur for A2DP source
        break;
    case ESP_A2D_MEDIA_CTRL_ACK_EVT:
    case BT_APP_HEART_BEAT_EVT: {
        bt_app_av_media_proc(event, param);
        break;
    }
    case ESP_A2D_REPORT_SNK_DELAY_VALUE_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        ESP_LOGI(BT_AV_TAG, "%s, delay value: %u * 1/10 ms", __func__, a2d->a2d_report_delay_value_stat.delay_value);
        break;
    }
    case ESP_A2D_REPORT_SNK_CODEC_CAPS_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        esp_a2d_mcc_t *sink_mcc = &a2d->a2d_report_snk_codec_caps_stat.mcc;
        ESP_LOGI(BT_AV_TAG, "sink codec type: %d", sink_mcc->type);
        /* for now only SBC stream is supported */
        if (sink_mcc->type == ESP_A2D_MCT_SBC) {
            ESP_LOGI(BT_AV_TAG, "sink codec capabilities: 0x%x-0x%x-0x%x-0x%x-0x%x-%d-%d",
                     sink_mcc->cie.sbc_info.samp_freq,
                     sink_mcc->cie.sbc_info.ch_mode,
                     sink_mcc->cie.sbc_info.block_len,
                     sink_mcc->cie.sbc_info.num_subbands,
                     sink_mcc->cie.sbc_info.alloc_mthd,
                     sink_mcc->cie.sbc_info.min_bitpool,
                     sink_mcc->cie.sbc_info.max_bitpool);
        }
        codec_set_preferred(a2d->a2d_report_snk_codec_caps_stat.conn_hdl, sink_mcc);
        break;
    }
    case ESP_A2D_SRC_SET_PREF_MCC_EVT: {
        a2d = (esp_a2d_cb_param_t *)(param);
        ESP_LOGI(BT_AV_TAG, "Set preferred media codec config result: conn_hdl: %d, set_status: %d",
                 a2d->a2d_set_pref_mcc_stat.conn_hdl, a2d->a2d_set_pref_mcc_stat.set_status);
        break;
    }
    default: {
        ESP_LOGE(BT_AV_TAG, "%s unhandled event: %d", __func__, event);
        break;
    }
    }
}

bool bt_speaker_init(const bt_speaker_config_t *cfg)
{
    char bda_str[18] = {0};

    s_cfg = *cfg;

    /* only Classic Bluetooth is used: release the controller memory for Bluetooth Low Energy */
    if (esp_bt_controller_mem_release(ESP_BT_MODE_BLE) != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "BLE memory release failed");
        return false;
    }

    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    if (esp_bt_controller_init(&bt_cfg) != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "controller init failed");
        return false;
    }
    if (esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT) != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "controller enable failed");
        return false;
    }

    esp_bluedroid_config_t bluedroid_cfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    bluedroid_cfg.ssp_en = cfg->ssp;
    if (esp_bluedroid_init_with_cfg(&bluedroid_cfg) != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "bluedroid init failed");
        return false;
    }

    if (esp_bluedroid_enable() != ESP_OK) {
        ESP_LOGE(BT_AV_TAG, "bluedroid enable failed");
        return false;
    }

    if (cfg->ssp) {
        /* set default parameters for Secure Simple Pairing */
        esp_bt_sp_param_t param_type = ESP_BT_SP_IOCAP_MODE;
        esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_IO;
        esp_bt_gap_set_security_param(param_type, &iocap, sizeof(uint8_t));
    }

    /*
     * Set default parameters for Legacy Pairing
     * Use variable pin, input pin code when pairing
     */
    esp_bt_pin_type_t pin_type = ESP_BT_PIN_TYPE_VARIABLE;
    esp_bt_pin_code_t pin_code;
    esp_bt_gap_set_pin(pin_type, 0, pin_code);

    ESP_LOGI(BT_AV_TAG, "Own address:[%s]", bda2str((uint8_t *)esp_bt_dev_get_address(), bda_str, sizeof(bda_str)));
    if (!bt_app_task_start_up()) {
        ESP_LOGE(BT_AV_TAG, "application task failed");
        return false;
    }
    return true;
}

void bt_speaker_start(void)
{
    /* Bluetooth device name, connection mode and profile set up */
    bt_app_work_dispatch(bt_av_hdl_stack_evt, BT_APP_STACK_UP_EVT, NULL, 0, NULL, NULL);
}
