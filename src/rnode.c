/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <syslog.h>

#include "rnode.h"
#include "kiss.h"
#include "protocol.h"
#include "queue.h"
#include "radio.h"

static const uint8_t firmware_version[] = { 1, 52 };
static const uint8_t mcu_id[] = { 1, 1 };
static radio_settings_t settings;

static void report_error(radio_error_t error) {
    static const uint8_t codes[] = {
        [RADIO_INIT_FAILED] = ERROR_INITRADIO,
        [RADIO_TX_FAILED] = ERROR_TXFAILED,
        [RADIO_TIMEOUT] = ERROR_MODEM_TIMEOUT,
    };
    kiss_send_u8(CMD_ERROR, codes[error]);
}

static void received(uint8_t rssi, int8_t snr, packet_view_t packet) {
    kiss_send_u8(CMD_STAT_RSSI, RSSI_OFFSET - rssi / 2);
    kiss_send_u8(CMD_STAT_SNR, snr);
    if (packet.data) {
        kiss_send(CMD_DATA, packet.data, packet.len);
    }
}

static void report_stats(csma_cw_t window, csma_channel_t channel) {
    static uint8_t last_band = 1;
    if (last_band != window.band) {
        uint8_t data[] = { window.band, window.min, window.max };
        kiss_send(CMD_STAT_CSMA, data, sizeof(data));
        last_band = window.band;
    }

    uint16_t airtime = channel.airtime * CHANNEL_SCALE;
    uint16_t long_airtime = channel.longterm_airtime * CHANNEL_SCALE;
    uint16_t util = channel.total_channel_util * CHANNEL_SCALE;
    uint16_t long_util = channel.longterm_channel_util * CHANNEL_SCALE;
    uint8_t data[] = {
        airtime >> 8, airtime, long_airtime >> 8, long_airtime,
        util >> 8, util, long_util >> 8, long_util,
        channel.current_rssi_dbm + RSSI_OFFSET, channel.noise_floor_dbm + RSSI_OFFSET,
        channel.possible_interference ? channel.current_rssi_dbm + RSSI_OFFSET : NO_INTERFERENCE
    };
    kiss_send(CMD_STAT_CHTM, data, sizeof(data));
}

bool rnode_init(const sx126x_config_t *hardware) {
    return radio_init(hardware, (radio_callbacks_t) {
        .received = received,
        .stats = report_stats,
        .error = report_error,
    });
}

static uint32_t read_be32(const uint8_t *data) {
    return ((uint32_t)data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
}

void rnode_command(uint8_t cmd, const uint8_t *data, size_t len) {
    switch (cmd) {
        case CMD_DATA:
            if (len && len <= PACKET_DATA_MAX && !queue_push(data, len)) {
                kiss_send_u8(CMD_ERROR, ERROR_QUEUE_FULL);
            }
            break;

        case CMD_DETECT:
            kiss_send_u8(cmd, DETECT_RESP);
            break;

        case CMD_FW_VERSION:
            kiss_send(cmd, firmware_version, sizeof(firmware_version));
            break;

        case CMD_PLATFORM:
            kiss_send_u8(cmd, PLATFORM_ID);
            break;

        case CMD_MCU:
            kiss_send(cmd, mcu_id, sizeof(mcu_id));
            break;

        case CMD_FREQUENCY: {
            if (len < sizeof(uint32_t)) return;
            uint32_t freq_hz = read_be32(data);
            if (freq_hz) {
                settings.freq_hz = freq_hz;
            }
            kiss_send_u32(cmd, settings.freq_hz);
            break;
        }

        case CMD_BANDWIDTH:
            if (len < sizeof(uint32_t)) return;
            sx126x_bw_from_hz(read_be32(data), &settings.bw);
            kiss_send_u32(cmd, sx126x_bw_hz(settings.bw));
            break;

        case CMD_TXPOWER:
        case CMD_SF: {
            if (!len) return;
            uint8_t *value = cmd == CMD_TXPOWER ? &settings.tx_power_dbm : &settings.sf;
            if (data[0]) {
                *value = data[0];
            }
            kiss_send_u8(cmd, *value);
            break;
        }

        case CMD_CR:
            if (!len) return;
            if (data[0] >= LORA_CR_BASE && data[0] <= LORA_CR_BASE + CR_4_8) {
                settings.cr = (cr_t)(data[0] - LORA_CR_BASE);
            }
            kiss_send_u8(cmd, settings.cr + LORA_CR_BASE);
            break;

        case CMD_RADIO_STATE:
            if (!len) return;
            if (data[0] == RADIO_STATE_ON && !radio_start(&settings)) {
                kiss_send_u8(cmd, RADIO_STATE_OFF);
            } else {
                kiss_send_u8(cmd, data[0]);
            }
            break;

        case CMD_LEAVE:
            break;

        default:
            syslog(LOG_WARNING, "RNode unknown %02X", cmd);
    }
}
