/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  SX126x
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <math.h>
#include <string.h>
#include <syslog.h>

#include "sx126x.h"
#include "linux.h"

enum {
    REG_LORA_SYNC_WORD_MSB = 0x0740,
    REG_OCP_CONFIGURATION  = 0x08E7,
    STANDBY_RC             = 0x00,
    LORA_MODEM             = 0x01,
    PA_RAMP_200U           = 0x04
};

enum {
    CMD_CLEAR_IRQ_STATUS    = 0x02,
    CMD_SET_DIO_IRQ_PARAMS  = 0x08,
    CMD_WRITE_REGISTER      = 0x0D,
    CMD_WRITE_BUFFER        = 0x0E,
    CMD_GET_IRQ_STATUS      = 0x12,
    CMD_GET_RX_BUFFER_STATUS = 0x13,
    CMD_GET_PACKET_STATUS   = 0x14,
    CMD_GET_RSSI            = 0x15,
    CMD_READ_BUFFER         = 0x1E,
    CMD_SET_STANDBY         = 0x80,
    CMD_SET_RX              = 0x82,
    CMD_SET_TX              = 0x83,
    CMD_SET_RF_FREQUENCY    = 0x86,
    CMD_CALIBRATE           = 0x89,
    CMD_SET_PACKET_TYPE     = 0x8A,
    CMD_SET_MODULATION      = 0x8B,
    CMD_SET_PACKET_PARAMS   = 0x8C,
    CMD_SET_TX_PARAMS       = 0x8E,
    CMD_SET_BUFFER_BASE     = 0x8F,
    CMD_SET_PA_CONFIG       = 0x95,
    CMD_SET_REGULATOR       = 0x96,
    CMD_SET_DIO3_TCXO       = 0x97,
    CMD_CALIBRATE_IMAGE     = 0x98,
    CMD_GET_STATUS          = 0xC0
};

enum {
    IRQ_TX_DONE             = 0x0001,
    IRQ_RX_DONE             = 0x0002,
    IRQ_PREAMBLE_DETECTED   = 0x0004,
    IRQ_HEADER_VALID        = 0x0010,
    IRQ_HEADER_ERR          = 0x0020,
    IRQ_CRC_ERR             = 0x0040,
    IRQ_ALL                 = 0x03FF
};

static const uint32_t bandwidth_hz[] = {
    [BW_7800]   = 7800,
    [BW_10400]  = 10400,
    [BW_15600]  = 15600,
    [BW_20800]  = 20800,
    [BW_31250]  = 31250,
    [BW_41700]  = 41700,
    [BW_62500]  = 62500,
    [BW_125000] = 125000,
    [BW_250000] = 250000,
    [BW_500000] = 500000,
};

static struct {
    _Atomic state_t state;
    sx126x_callbacks_t callbacks;
    uint8_t tx_offset, rx_offset, payload_len;
    header_type_t header_type;
    uint8_t preamble_len;
    crc_t crc;
    uint8_t sf, cr;
    uint32_t bw_hz;
    uint8_t calibrate_min, calibrate_max;
} radio = {
    .state = SX126X_IDLE,
    .payload_len = 32,
    .header_type = HEADER_EXPLICIT,
    .preamble_len = 12,
    .crc = CRC_ON,
};

bool sx126x_bw_from_hz(uint32_t hz, bw_t *bw) {
    if (!hz || !bw) {
        return false;
    }
    for (size_t i = 0; i < sizeof(bandwidth_hz) / sizeof(bandwidth_hz[0]); ++i) {
        if (bandwidth_hz[i] == hz) {
            *bw = (bw_t)i;
            return true;
        }
    }
    return false;
}

uint32_t sx126x_bw_hz(bw_t bw) {
    return (size_t)bw < sizeof(bandwidth_hz) / sizeof(bandwidth_hz[0]) ? bandwidth_hz[bw] : 0;
}

static bool write_param(uint8_t command, uint8_t value) {
    uint8_t msg[] = { command, value };
    return sx126x_spi_write(msg, sizeof(msg));
}

static void write_reg(uint16_t reg, const uint8_t *buf, size_t len) {
    uint8_t msg[len + 3];
    msg[0] = CMD_WRITE_REGISTER;
    msg[1] = reg >> 8;
    msg[2] = reg & 0xFF;
    memcpy(msg + 3, buf, len);
    sx126x_spi_write(msg, sizeof(msg));
}

static void set_packet_params(uint8_t preamble, header_type_t header, uint8_t payload, crc_t crc) {
    uint8_t msg[] = { CMD_SET_PACKET_PARAMS, 0, preamble, header, payload, crc, 0, 0, 0, 0 };
    sx126x_spi_write(msg, sizeof(msg));
}

static void clear_irq_status(uint16_t mask) {
    uint8_t msg[] = { CMD_CLEAR_IRQ_STATUS, mask >> 8, mask & 0xFF };
    sx126x_spi_write(msg, sizeof(msg));
}

static void set_irq_mask(void) {
    const uint16_t mask = IRQ_HEADER_VALID | IRQ_TX_DONE | IRQ_RX_DONE | IRQ_HEADER_ERR |
                          IRQ_CRC_ERR | IRQ_PREAMBLE_DETECTED;
    uint8_t msg[] = {
        CMD_SET_DIO_IRQ_PARAMS,
        mask >> 8, mask & 0xFF,
        mask >> 8, mask & 0xFF, /* DIO1 */
        0, 0, 0, 0             /* DIO2, DIO3 */
    };
    sx126x_wait_on_busy();
    clear_irq_status(IRQ_ALL);
    sx126x_spi_write(msg, sizeof(msg));
}

static uint16_t get_irq_status(void) {
    uint8_t cmd = CMD_GET_IRQ_STATUS;
    uint8_t ans[3] = {0};
    sx126x_spi_query(&cmd, 1, ans, sizeof(ans));
    return (ans[1] << 8) | ans[2];
}

static void receive_packet(void) {
    uint8_t cmd = CMD_GET_RX_BUFFER_STATUS;
    uint8_t ans[3] = {0};
    sx126x_spi_query(&cmd, 1, ans, sizeof(ans));
    radio.rx_offset = ans[2];
    radio.payload_len = ans[1];
    if (radio.callbacks.rx_done) {
        radio.callbacks.rx_done(radio.payload_len);
    }
}

void sx126x_set_callbacks(sx126x_callbacks_t callbacks) {
    radio.callbacks = callbacks;
}

void sx126x_handle_timeout(void) {
    if (radio.callbacks.timeout) {
        radio.callbacks.timeout();
    }
}

static void notify_medium(cause_medium_t cause, const char *event) {
    syslog(LOG_INFO, "IRQ: %s", event);
    if (radio.callbacks.medium) {
        radio.callbacks.medium(cause);
    }
}

void sx126x_handle_irq(void) {
    static bool crc_ok = true;
    uint16_t status = get_irq_status();

    if (status & IRQ_CRC_ERR) {
        syslog(LOG_INFO, "IRQ: CRC ERR");
        crc_ok = false;
    }
    if (status & IRQ_PREAMBLE_DETECTED) {
        crc_ok = true;
        notify_medium(CAUSE_PREAMBLE_DETECTED, "PREAMBLE DETECTED");
    }
    if (status & IRQ_HEADER_VALID) {
        notify_medium(CAUSE_HEADER_VALID, "HEADER VALID");
    }
    if (status & IRQ_HEADER_ERR) {
        notify_medium(CAUSE_HEADER_ERR, "HEADER ERR");
    }
    if (status & IRQ_RX_DONE) {
        notify_medium(CAUSE_RX_DONE, "RX DONE");
        if (crc_ok) {
            receive_packet();
        }
    }
    if (status & IRQ_TX_DONE) {
        notify_medium(CAUSE_TX_DONE, "TX DONE");
        if (radio.callbacks.tx_done) {
            radio.callbacks.tx_done();
        }
    }

    clear_irq_status(0x7F);
    set_irq_mask();
}

bool sx126x_begin(void) {
    sx126x_hw_reset();
    radio.state = SX126X_IDLE;
    sx126x_switch_ant(SX126X_IDLE);

    if (!write_param(CMD_SET_STANDBY, STANDBY_RC) ||
        (sx126x_get_status_mode() & 0x70) != STATUS_MODE_STDBY_RC ||
        !write_param(CMD_SET_PACKET_TYPE, LORA_MODEM)) {
        return false;
    }

    uint8_t base_addr[] = { CMD_SET_BUFFER_BASE, 0, 0 };
    sx126x_wait_on_busy();
    sx126x_spi_write(base_addr, sizeof(base_addr));
    set_irq_mask();
    return true;
}

static void calibrate(void) {
    write_param(CMD_SET_STANDBY, STANDBY_RC);
    write_param(CMD_CALIBRATE, 0xFF);
}

static void calibrate_image(void) {
    uint8_t msg[] = { CMD_CALIBRATE_IMAGE, radio.calibrate_min, radio.calibrate_max };
    sx126x_wait_on_busy();
    sx126x_spi_write(msg, sizeof(msg));
}

void sx126x_set_dio3_txco_ctrl(uint8_t voltage, uint16_t delay) {
    uint8_t msg[] = { CMD_SET_DIO3_TCXO, voltage, 0, delay >> 8, delay & 0xFF };
    sx126x_spi_write(msg, sizeof(msg));
    calibrate();
}

void sx126x_recalibrate(void) {
    calibrate();
    calibrate_image();
}

void sx126x_set_freq(uint64_t hz) {
    static const struct {
        uint64_t upper_hz;
        uint8_t min, max;
    } bands[] = {
        { 446000000, 0x6B, 0x6F }, /* 430–440 MHz */
        { 734000000, 0x75, 0x81 }, /* 470–510 MHz */
        { 828000000, 0xC1, 0xC5 }, /* 779–787 MHz */
        { 877000000, 0xD7, 0xDB }, /* 863–870 MHz */
        { UINT64_MAX, 0xE1, 0xE9 } /* 902–928 MHz */
    };
    size_t i = 0;
    while (i + 1 < sizeof(bands) / sizeof(bands[0]) && hz >= bands[i].upper_hz) {
        ++i;
    }
    radio.calibrate_min = bands[i].min;
    radio.calibrate_max = bands[i].max;
    calibrate_image();

    uint64_t freq = hz * 33554432 / 32000000;
    uint8_t msg[] = { CMD_SET_RF_FREQUENCY, (freq >> 24) & 0xFF, (freq >> 16) & 0xFF,
                      (freq >> 8) & 0xFF, freq & 0xFF };
    sx126x_wait_on_busy();
    sx126x_spi_write(msg, sizeof(msg));
}

void sx126x_set_tx_power(uint8_t db) {
    /* Tuned for E22-...M30S */
    if (db > 30) {
        db = 30;
    } else if (db < 8) {
        db = 8;
    }

    uint8_t pa_config[] = { CMD_SET_PA_CONFIG, 0x04, 0x07, 0x00, 0x01 };
    sx126x_wait_on_busy();
    sx126x_spi_write(pa_config, sizeof(pa_config));

    uint8_t ocp_param = db > 22 ? 0x38 : 0x18;
    sx126x_wait_on_busy();
    write_reg(REG_OCP_CONFIGURATION, &ocp_param, 1);
    write_param(CMD_SET_REGULATOR, db > 22 ? 0x01 : 0x11);

    uint8_t tx_params[] = { CMD_SET_TX_PARAMS, (uint8_t)(db - 17), PA_RAMP_200U };
    sx126x_wait_on_busy();
    sx126x_spi_write(tx_params, sizeof(tx_params));
}

void sx126x_set_lora_modulation(uint8_t sf, bw_t bw, cr_t cr, ldro_t ldro) {
    uint8_t msg[] = { CMD_SET_MODULATION, sf, bw, cr, ldro, 0, 0, 0, 0 };
    radio.sf = sf;
    radio.cr = cr + 4;
    radio.bw_hz = sx126x_bw_hz(bw);

    sx126x_wait_on_busy();
    sx126x_spi_write(msg, sizeof(msg));
}

void sx126x_set_lora_packet(header_type_t header_type, uint8_t preamble_len, uint8_t payload_len, crc_t crc) {
    sx126x_wait_on_busy();
    set_packet_params(preamble_len, header_type, payload_len, crc);
    radio.preamble_len = preamble_len;
    radio.header_type = header_type;
    radio.crc = crc;
}

void sx126x_set_sync_word(uint16_t x) {
    uint8_t msg[] = { x >> 8, x & 0xFF };
    if (x <= 0xFF) {
        msg[0] = (x & 0xF0) | 0x04;
        msg[1] = (x << 4) | 0x04;
    }
    sx126x_wait_on_busy();
    write_reg(REG_LORA_SYNC_WORD_MSB, msg, sizeof(msg));
}

void sx126x_begin_packet(void) {
    radio.payload_len = 0;
    radio.tx_offset = 0;
}

void sx126x_write(const uint8_t *buf, uint8_t len) {
    sx126x_wait_on_busy();
    uint8_t msg[len + 2];
    msg[0] = CMD_WRITE_BUFFER;
    msg[1] = radio.tx_offset;
    memcpy(msg + 2, buf, len);
    radio.tx_offset += len;
    sx126x_spi_write(msg, sizeof(msg));
    radio.payload_len += len;
}

static void start_transfer(state_t state, uint32_t timeout) {
    radio.state = state;
    sx126x_wait_on_busy();
    set_packet_params(radio.preamble_len, radio.header_type, radio.payload_len, radio.crc);
    set_irq_mask();
    sx126x_switch_ant(state);

    uint8_t msg[] = { state == SX126X_TX ? CMD_SET_TX : CMD_SET_RX,
                      (timeout >> 16) & 0xFF, (timeout >> 8) & 0xFF, timeout & 0xFF };
    sx126x_wait_on_busy();
    sx126x_spi_write(msg, sizeof(msg));
}

void sx126x_end_packet(void) {
    start_transfer(SX126X_TX, 0);
}

void sx126x_request(uint32_t timeout) {
    if (timeout == RX_CONTINUOUS) {
        start_transfer(SX126X_RX_CONTINUOUS, timeout);
        return;
    }
    timeout <<= 6;
    start_transfer(SX126X_RX_SINGLE, timeout > 0xFFFFFF ? RX_SINGLE : timeout);
}

uint8_t sx126x_available(void) {
    return radio.payload_len;
}

void sx126x_read(uint8_t *buf, uint16_t len) {
    sx126x_wait_on_busy();
    uint8_t cmd[] = { CMD_READ_BUFFER, radio.rx_offset };
    uint8_t ans[len + 1];
    sx126x_spi_query(cmd, sizeof(cmd), ans, sizeof(ans));
    memcpy(buf, ans + 1, len);
    radio.payload_len = radio.payload_len > len ? radio.payload_len - len : 0;
}

void sx126x_packet_signal(float *rssi, float *snr, float *signal_rssi) {
    uint8_t raw_rssi, raw_signal_rssi;
    int8_t raw_snr;
    sx126x_packet_signal_raw(&raw_rssi, &raw_snr, &raw_signal_rssi);
    *rssi = -(float)raw_rssi / 2.0f;
    *snr = (float)raw_snr / 4.0f;
    *signal_rssi = -(float)raw_signal_rssi / 2.0f;
}

void sx126x_packet_signal_raw(uint8_t *rssi, int8_t *snr, uint8_t *signal_rssi) {
    uint8_t cmd = CMD_GET_PACKET_STATUS;
    uint8_t ans[4] = {0};
    sx126x_wait_on_busy();
    sx126x_spi_query(&cmd, 1, ans, sizeof(ans));
    *rssi = ans[1];
    *snr = (int8_t)ans[2];
    *signal_rssi = ans[3];
}

int8_t sx126x_current_rssi(void) {
    uint8_t cmd = CMD_GET_RSSI;
    uint8_t raw = 0;
    sx126x_wait_on_busy();
    sx126x_spi_query(&cmd, 1, &raw, 1);
    return -raw / 2;
}

uint32_t sx126x_air_time(uint16_t len, uint32_t *preamble_ms, uint32_t *data_ms) {
    float t_sym = (powf(2, radio.sf) / radio.bw_hz) * 1000.0f;
    float bits = 8.0f * len - 4.0f * radio.sf + 8.0f;
    bits += 16.0f;  /* CRC */
    bits += 20.0f;  /* Header */

    uint16_t payload = ceil(bits / 4.0f / radio.sf) * radio.cr + 8;
    uint32_t preamble = (radio.preamble_len + 4.25f) * t_sym;
    uint32_t data = payload * t_sym;

    if (preamble_ms) {
        *preamble_ms = preamble;
    }
    if (data_ms) {
        *data_ms = data;
    }
    return preamble + data;
}

state_t sx126x_get_state(void) {
    return radio.state;
}

status_mode_t sx126x_get_status_mode(void) {
    uint8_t msg[] = { CMD_GET_STATUS, 0 };
    uint8_t res[2] = {0};
    sx126x_spi_exchange(msg, res, sizeof(msg));
    return res[1];
}
