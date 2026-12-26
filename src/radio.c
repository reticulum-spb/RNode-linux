/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <syslog.h>

#include "radio.h"
#include "queue.h"
#include "util.h"

#define PREAMBLE_MIN_SYMBOLS  18
#define SYNC_WORD             0x1424
#define CALIBRATE_PERIOD_MS   60000
#define IRQ_TIMEOUT_MS        60000
#define RSSI_INTERVAL_MS      1000
#define RECOVERY_DELAY_MS     1000
#define TX_TIMEOUT_FACTOR     2

/* Only the event loop operates the radio. Each mode has one main deadline. */
static struct {
    enum { MODE_OFF, MODE_RX, MODE_TX, MODE_RECOVERY } mode;
    radio_settings_t settings;
    radio_callbacks_t callbacks;
    packet_frame_t tail;
    uint64_t deadline_ms;
    uint64_t calibrate_at_ms;
    uint64_t next_rssi_ms;
    uint64_t next_tx_ms;
    uint64_t busy_until_ms;
    uint32_t header_timeout_ms;
    uint32_t data_timeout_ms;
} radio;

static void reset_packet_state(void) {
    radio.tail.len = 0;
    radio.busy_until_ms = 0;
    packet_reset();
    csma_set_busy(false, monotonic_ms());
}

/* Match RNode firmware: target 24 ms, or 6 ms above 30 kbit/s. */
static uint8_t preamble_symbols(const radio_settings_t *s) {
    uint32_t bw = sx126x_bw_hz(s->bw);
    uint32_t chips = 1U << s->sf;
    uint32_t bitrate = bw * s->sf * 4 / (chips * (LORA_CR_BASE + s->cr));
    uint32_t target_ms = bitrate > 30000 ? 6 : 24;
    uint32_t symbols = (target_ms * bw + 1000 * chips - 1) / (1000 * chips);
    return symbols < PREAMBLE_MIN_SYMBOLS ? PREAMBLE_MIN_SYMBOLS : symbols;
}

static bool start_receiver(void) {
    const radio_settings_t *s = &radio.settings;
    reset_packet_state();
    if (s->sf < 5 || s->sf > 12 || !sx126x_begin() ||
        !sx126x_set_dio3_txco_ctrl(DIO3_OUTPUT_1_8, TXCO_DELAY_10) ||
        !sx126x_set_freq(s->freq_hz) ||
        !sx126x_set_tx_power(s->tx_power_dbm) ||
        !sx126x_set_lora_modulation(s->sf, s->bw, s->cr, LDRO_OFF) ||
        !sx126x_set_lora_packet(HEADER_EXPLICIT, preamble_symbols(s), PACKET_FRAME_MAX, CRC_ON) ||
        !sx126x_set_sync_word(SYNC_WORD) ||
        !sx126x_request(RX_CONTINUOUS)) {
        radio.mode = MODE_OFF;
        syslog(LOG_ERR, "Radio initialization failed");
        radio.callbacks.error(RADIO_INIT_FAILED);
        return false;
    }

    uint32_t header_ms, data_ms;
    sx126x_air_time(PACKET_FRAME_MAX, &header_ms, &data_ms);
    /* Allow half a frame of extra time for each receive phase. */
    radio.header_timeout_ms = header_ms + header_ms / 2;
    radio.data_timeout_ms = data_ms + data_ms / 2;

    uint64_t now = monotonic_ms();
    radio.mode = MODE_RX;
    radio.next_tx_ms = now;
    radio.next_rssi_ms = now;
    radio.calibrate_at_ms = now + CALIBRATE_PERIOD_MS;
    radio.deadline_ms = now + IRQ_TIMEOUT_MS;
    syslog(LOG_INFO, "Radio ready");
    return true;
}

bool radio_start(const radio_settings_t *settings) {
    radio.settings = *settings;
    return start_receiver();
}

static void recover(radio_error_t error) {
    reset_packet_state();
    radio.mode = MODE_RECOVERY;
    radio.deadline_ms = monotonic_ms() + RECOVERY_DELAY_MS;
    syslog(LOG_WARNING, "Radio failure, scheduling restart");
    radio.callbacks.error(error);
}

static void medium_changed(cause_medium_t cause) {
    if (radio.mode != MODE_RX) return;

    uint64_t now = monotonic_ms();
    switch (cause) {
        case CAUSE_PREAMBLE_DETECTED:
        case CAUSE_HEADER_VALID:
            csma_set_busy(true, now);
            radio.busy_until_ms = now + (cause == CAUSE_HEADER_VALID
                ? radio.data_timeout_ms : radio.header_timeout_ms);
            break;

        case CAUSE_RX_DONE:
        case CAUSE_HEADER_ERR:
            csma_set_busy(false, now);
            radio.busy_until_ms = 0;
            radio.next_tx_ms = now + csma_backoff_ms(now);
            break;

        default:
            break;
    }
}

static bool rx_done(uint16_t len) {
    if (!len || len > PACKET_FRAME_MAX) return true;

    uint8_t frame[PACKET_FRAME_MAX];
    uint8_t rssi, signal_rssi;
    int8_t snr;
    if (!sx126x_packet_signal_raw(&rssi, &snr, &signal_rssi) || !sx126x_read(frame, len)) {
        return false;
    }
    radio.callbacks.received(rssi, snr, packet_decode(frame, len));
    return true;
}

static bool transmit(const packet_frame_t *frame) {
    if (!sx126x_transmit(frame->data, frame->len)) {
        return false;
    }

    uint64_t now = monotonic_ms();
    uint32_t airtime_ms = sx126x_air_time(frame->len, NULL, NULL);
    radio.mode = MODE_TX;
    radio.deadline_ms = now + TX_TIMEOUT_FACTOR * airtime_ms;
    csma_set_busy(true, now);
    csma_record_airtime(airtime_ms, now);
    return true;
}

static bool tx_done(void) {
    if (radio.mode != MODE_TX) return true;
    if (radio.tail.len) {
        bool ok = transmit(&radio.tail);
        radio.tail.len = 0;
        return ok;
    }

    uint64_t now = monotonic_ms();
    csma_set_busy(false, now);
    if (now >= radio.calibrate_at_ms) {
        if (!sx126x_recalibrate()) return false;
        radio.calibrate_at_ms = now + CALIBRATE_PERIOD_MS;
    }
    if (!sx126x_request(RX_CONTINUOUS)) return false;

    radio.mode = MODE_RX;
    radio.next_tx_ms = now;
    radio.callbacks.stats(csma_window(now), csma_channel(now));
    return true;
}

bool radio_init(const sx126x_config_t *hardware, radio_callbacks_t callbacks) {
    radio.callbacks = callbacks;
    sx126x_set_callbacks((sx126x_callbacks_t) {
        .rx_done = rx_done,
        .tx_done = tx_done,
        .medium = medium_changed,
    });
    return sx126x_init(hardware);
}

int radio_irq_fd(void) {
    return radio.mode == MODE_RX || radio.mode == MODE_TX ? sx126x_irq_fd() : -1;
}

void radio_handle_irq(void) {
    if (!sx126x_handle_irq()) {
        recover(radio.mode == MODE_TX ? RADIO_TX_FAILED : RADIO_TIMEOUT);
    } else if (radio.mode == MODE_RX) {
        radio.deadline_ms = monotonic_ms() + IRQ_TIMEOUT_MS;
    }
}

int radio_timeout_ms(void) {
    if (radio.mode == MODE_OFF) return -1;

    uint64_t deadline = radio.deadline_ms;
    if (radio.mode == MODE_RX) {
        uint64_t next = radio.busy_until_ms;
        if (!next) {
            next = radio.next_rssi_ms;
            if (!queue_empty() && radio.next_tx_ms < next) {
                next = radio.next_tx_ms;
            }
        }
        if (next < deadline) deadline = next;
    }

    uint64_t now = monotonic_ms();
    return deadline > now ? (int)(deadline - now) : 0;
}

void radio_tick(void) {
    if (radio.mode == MODE_OFF) return;

    uint64_t now = monotonic_ms();
    if (now >= radio.deadline_ms) {
        if (radio.mode == MODE_TX) {
            recover(RADIO_TIMEOUT);
        } else {
            /* One restart on IRQ inactivity or after a failed transfer. */
            start_receiver();
        }
        return;
    }
    if (radio.mode != MODE_RX) return;

    if (radio.busy_until_ms) {
        if (now < radio.busy_until_ms) return;
        csma_set_busy(false, now);
        radio.busy_until_ms = 0;
    }

    if (now >= radio.next_rssi_ms) {
        int8_t rssi_dbm;
        if (!sx126x_current_rssi(&rssi_dbm)) {
            recover(RADIO_TIMEOUT);
            return;
        }
        csma_sample_rssi(rssi_dbm);
        radio.next_rssi_ms = now + RSSI_INTERVAL_MS;
    }

    if (!queue_empty() && now >= radio.next_tx_ms) {
        packet_view_t packet = queue_pop();
        packet_frame_t first;
        if (!packet_encode(packet.data, packet.len, &first, &radio.tail) || !transmit(&first)) {
            recover(RADIO_TX_FAILED);
        }
    }
}
