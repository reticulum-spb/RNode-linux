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
#include "packet.h"
#include "protocol.h"
#include "queue.h"
#include "sx126x.h"
#include "util.h"

#define CALIBRATE_PERIOD_S 60

static struct {
    uint32_t freq_hz;
    bw_t bw;
    cr_t cr;
    uint8_t tx_power;
    uint8_t sf;
    uint64_t calibrate_at_s;
} radio;

static packet_frame_t pending_tx;

void rnode_start(void) {
    sx126x_begin();
    sx126x_set_dio3_txco_ctrl(DIO3_OUTPUT_1_8, TXCO_DELAY_10);
    sx126x_set_freq(radio.freq_hz);
    sx126x_set_tx_power(radio.tx_power);
    sx126x_set_lora_modulation(radio.sf, radio.bw, radio.cr, LDRO_OFF);
    sx126x_set_lora_packet(HEADER_EXPLICIT, 25, 15, CRC_ON);
    sx126x_set_sync_word(0x1424);
    sx126x_request(RX_CONTINUOUS);

    uint32_t header_ms, data_ms;
    sx126x_air_time(PACKET_FRAME_MAX, &header_ms, &data_ms);
    queue_set_busy_timeout(header_ms * 3 / 2, data_ms * 3 / 2);
    radio.calibrate_at_s = monotonic_ms() / 1000 + CALIBRATE_PERIOD_S;
    syslog(LOG_INFO, "Radio ready");
}

static uint32_t read_be32(const uint8_t *data) {
    return ((uint32_t)data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
}

void rnode_command(uint8_t cmd, const uint8_t *data, size_t len) {
    switch (cmd) {
        case CMD_DATA:
            if (len > 0 && len <= PACKET_DATA_MAX) {
                queue_push(data, len);
            }
            break;

        case CMD_DETECT:
            kiss_send_u8(cmd, DETECT_RESP);
            break;

        case CMD_FW_VERSION:
            kiss_send(cmd, (const uint8_t[]){1, 52}, 2);
            break;

        case CMD_PLATFORM:
            kiss_send_u8(cmd, 0x60);
            break;

        case CMD_MCU:
            kiss_send(cmd, (const uint8_t[]){1, 1}, 2);
            break;

        case CMD_FREQUENCY: {
            if (len < 4) return;
            uint32_t freq_hz = read_be32(data);
            if (freq_hz) {
                radio.freq_hz = freq_hz;
            }
            kiss_send_u32(cmd, radio.freq_hz);
            break;
        }

        case CMD_BANDWIDTH:
            if (len < 4) return;
            sx126x_bw_from_hz(read_be32(data), &radio.bw);
            kiss_send_u32(cmd, sx126x_bw_hz(radio.bw));
            break;

        case CMD_TXPOWER:
        case CMD_SF: {
            if (!len) return;
            uint8_t *setting = cmd == CMD_TXPOWER ? &radio.tx_power : &radio.sf;
            if (data[0]) {
                *setting = data[0];
            }
            kiss_send_u8(cmd, *setting);
            break;
        }

        case CMD_CR:
            if (!len) return;
            if (data[0] >= 4 && data[0] <= 8) {
                radio.cr = (cr_t)(data[0] - 4);
            }
            kiss_send_u8(cmd, radio.cr + 4);
            break;

        case CMD_RADIO_STATE:
            if (!len) return;
            if (data[0] == RADIO_STATE_ON) {
                rnode_start();
                syslog(LOG_INFO, "Radio on");
            }
            kiss_send_u8(cmd, data[0]);
            break;

        case CMD_LEAVE:
            break;

        default:
            syslog(LOG_WARNING, "RNode unknown %02X", cmd);
    }
}

static void send_frame(const packet_frame_t *frame) {
    syslog(LOG_INFO, "TX buf (%d bytes)", frame->len - 1);
    sx126x_begin_packet();
    sx126x_write(frame->data, frame->len);
    sx126x_end_packet();
    syslog(LOG_INFO, "TX buf done");
}

uint32_t rnode_to_air(const uint8_t *buf, size_t len) {
    packet_frame_t first;
    if (!packet_encode(buf, len, &first, &pending_tx)) {
        return 0;
    }

    /* Airtime accounting uses the payload length without the RNode header. */
    uint32_t airtime_ms = sx126x_air_time(first.len - 1, NULL, NULL);
    if (pending_tx.len) {
        airtime_ms += sx126x_air_time(pending_tx.len - 1, NULL, NULL);
    }

    send_frame(&first);
    return airtime_ms;
}

void rnode_tx_done(void) {
    if (pending_tx.len) {
        send_frame(&pending_tx);
        pending_tx.len = 0;
        return;
    }

    uint64_t now_s = monotonic_ms() / 1000;
    if (now_s > radio.calibrate_at_s) {
        syslog(LOG_INFO, "Calibrate");
        radio.calibrate_at_s = now_s + CALIBRATE_PERIOD_S;
        sx126x_recalibrate();
    }
    sx126x_request(RX_CONTINUOUS);
}

void rnode_rx_done(uint16_t len) {
    if (len == 0 || len > PACKET_FRAME_MAX) {
        return;
    }

    uint8_t frame[PACKET_FRAME_MAX];
    uint8_t rssi, signal_rssi;
    int8_t snr;
    sx126x_packet_signal_raw(&rssi, &snr, &signal_rssi);
    sx126x_read(frame, len);

    kiss_send_u8(CMD_STAT_RSSI, 157 - rssi);
    kiss_send_u8(CMD_STAT_SNR, snr);

    packet_view_t packet = packet_decode(frame, len);
    if (packet.data) {
        kiss_send(CMD_DATA, packet.data, packet.len);
    }
}

void rnode_send_stat_csma(const csma_cw_t *cw) {
    uint8_t data[] = { cw->band, cw->min, cw->max };
    kiss_send(CMD_STAT_CSMA, data, sizeof(data));
}

void rnode_send_stat_channel(const csma_channel_t *channel) {
    uint16_t airtime = channel->airtime * 100 * 100;
    uint16_t long_airtime = channel->longterm_airtime * 100 * 100;
    uint16_t util = channel->total_channel_util * 100 * 100;
    uint16_t long_util = channel->longterm_channel_util * 100 * 100;
    uint8_t data[] = {
        airtime >> 8, airtime, long_airtime >> 8, long_airtime,
        util >> 8, util, long_util >> 8, long_util,
        channel->current_rssi, channel->noise_floor, 0xFF
    };
    kiss_send(CMD_STAT_CHTM, data, sizeof(data));
}
