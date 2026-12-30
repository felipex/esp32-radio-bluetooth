/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */

/* Choice of the SBC configuration. */
#include <stdbool.h>
#include <string.h>
#include "esp_log.h"
#include "codec.h"

#define BT_AV_TAG             "BT_AV"

static bool is_one_bit_set_u8(uint8_t v)
{
    return (v != 0) && ((v & (uint8_t)(v - 1)) == 0);
}

static bool check_pref_mcc_against_sink_caps(const esp_a2d_mcc_t *sink_caps, const esp_a2d_mcc_t *pref_mcc)
{
    const esp_a2d_cie_sbc_t *caps;
    const esp_a2d_cie_sbc_t *cfg;

    if (sink_caps == NULL || pref_mcc == NULL) {
        return false;
    }
    if (sink_caps->type != pref_mcc->type) {
        return false;
    }

    if (pref_mcc->type != ESP_A2D_MCT_SBC) {
        return false;
    }

    caps = &sink_caps->cie.sbc_info;
    cfg = &pref_mcc->cie.sbc_info;

    /* For preferred configuration, each field should select a single value (one bit) */
    if (!is_one_bit_set_u8(cfg->samp_freq) || ((cfg->samp_freq & caps->samp_freq) != cfg->samp_freq)) {
        return false;
    }
    if (!is_one_bit_set_u8(cfg->ch_mode) || ((cfg->ch_mode & caps->ch_mode) != cfg->ch_mode)) {
        return false;
    }
    if (!is_one_bit_set_u8(cfg->block_len) || ((cfg->block_len & caps->block_len) != cfg->block_len)) {
        return false;
    }
    if (!is_one_bit_set_u8(cfg->num_subbands) || ((cfg->num_subbands & caps->num_subbands) != cfg->num_subbands)) {
        return false;
    }
    if (!is_one_bit_set_u8(cfg->alloc_mthd) || ((cfg->alloc_mthd & caps->alloc_mthd) != cfg->alloc_mthd)) {
        return false;
    }

    if (cfg->min_bitpool < caps->min_bitpool || cfg->max_bitpool > caps->max_bitpool || cfg->min_bitpool > cfg->max_bitpool) {
        return false;
    }

    return true;
}

void codec_set_preferred(esp_a2d_conn_hdl_t conn_hdl, const esp_a2d_mcc_t *sink_caps)
{
    esp_a2d_mcc_t pref_mcc;

    memset(&pref_mcc, 0, sizeof(pref_mcc));
    pref_mcc.type = ESP_A2D_MCT_SBC;
    pref_mcc.cie.sbc_info.samp_freq    = ESP_A2D_SBC_CIE_SF_44K;
    pref_mcc.cie.sbc_info.ch_mode      = ESP_A2D_SBC_CIE_CH_MODE_JOINT_STEREO;
    pref_mcc.cie.sbc_info.block_len    = ESP_A2D_SBC_CIE_BLOCK_LEN_16;
    pref_mcc.cie.sbc_info.num_subbands = ESP_A2D_SBC_CIE_NUM_SUBBANDS_8;
    pref_mcc.cie.sbc_info.alloc_mthd   = ESP_A2D_SBC_CIE_ALLOC_MTHD_LOUDNESS;
    pref_mcc.cie.sbc_info.min_bitpool  = 2;
    pref_mcc.cie.sbc_info.max_bitpool  = 40;   // below the usual 53 to leave radio time for Wi-Fi

    if (!check_pref_mcc_against_sink_caps(sink_caps, &pref_mcc)) {
        ESP_LOGW(BT_AV_TAG, "pref_mcc not supported by sink");
        return;
    }

    esp_err_t ret = esp_a2d_source_set_pref_mcc(conn_hdl, &pref_mcc);
    ESP_LOGD(BT_AV_TAG, "Set pref_mcc result: %s", esp_err_to_name(ret));
}
