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
    REG_TX_CLAMP_CONFIG    = 0x08D8,
    REG_OCP_CONFIGURATION  = 0x08E7,
    STANDBY_RC             = 0x00,
    LORA_MODEM             = 0x01,
    REGULATOR_DCDC         = 0x01,
    PA_RAMP_200_US         = 0x04,
    STATUS_MODE_MASK       = 0x70,
    STATUS_MODE_STDBY_RC   = 0x20,
    CALIBRATE_ALL          = 0xFF,
    XTAL_HZ                = 32000000,
    PLL_SCALE              = 1 << 25,
    TIMEOUT_TICKS_PER_MS   = 64,
    MAX_TIMEOUT_TICKS      = 0xFFFFFF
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
    CMD_READ_REGISTER       = 0x1D,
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
    sx126x_callbacks_t callbacks;
    uint8_t rx_offset, rx_remaining, rx_payload_len;
    bool crc_error;
    header_type_t header_type;
    uint8_t preamble_len;
    crc_t crc;
    uint8_t sf, cr;
    uint32_t bw_hz;
    uint8_t calibrate_min, calibrate_max;
} radio = {
    .rx_payload_len = UINT8_MAX,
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

static bool write_reg(uint16_t reg, const uint8_t *buf, size_t len) {
    uint8_t msg[len + 3];
    msg[0] = CMD_WRITE_REGISTER;
    msg[1] = reg >> 8;
    msg[2] = reg & 0xFF;
    memcpy(msg + 3, buf, len);
    return sx126x_spi_write(msg, sizeof(msg));
}

static bool set_packet_params(uint8_t preamble, header_type_t header, uint8_t payload, crc_t crc) {
    uint8_t msg[] = { CMD_SET_PACKET_PARAMS, 0, preamble, header, payload, crc, 0, 0, 0, 0 };
    return sx126x_spi_write(msg, sizeof(msg));
}

static bool clear_irq_status(uint16_t mask) {
    uint8_t msg[] = { CMD_CLEAR_IRQ_STATUS, mask >> 8, mask & 0xFF };
    return sx126x_spi_write(msg, sizeof(msg));
}

static bool set_irq_mask(void) {
    const uint16_t mask = IRQ_HEADER_VALID | IRQ_TX_DONE | IRQ_RX_DONE | IRQ_HEADER_ERR |
                          IRQ_CRC_ERR | IRQ_PREAMBLE_DETECTED;
    uint8_t msg[] = {
        CMD_SET_DIO_IRQ_PARAMS,
        mask >> 8, mask & 0xFF,
        mask >> 8, mask & 0xFF, /* DIO1 */
        0, 0, 0, 0             /* DIO2, DIO3 */
    };
    return clear_irq_status(IRQ_ALL) && sx126x_spi_write(msg, sizeof(msg));
}

static bool receive_packet(void) {
    uint8_t cmd = CMD_GET_RX_BUFFER_STATUS;
    uint8_t ans[3];
    if (!sx126x_spi_query(&cmd, 1, ans, sizeof(ans))) {
        return false;
    }
    radio.rx_offset = ans[2];
    radio.rx_remaining = ans[1];
    return !radio.callbacks.rx_done || radio.callbacks.rx_done(radio.rx_remaining);
}

void sx126x_set_callbacks(sx126x_callbacks_t callbacks) {
    radio.callbacks = callbacks;
}

static void notify_medium(cause_medium_t cause, const char *event) {
    syslog(LOG_INFO, "IRQ: %s", event);
    if (radio.callbacks.medium) {
        radio.callbacks.medium(cause);
    }
}

bool sx126x_handle_irq(void) {
    if (!sx126x_read_irq_event()) {
        return false;
    }
    uint8_t cmd = CMD_GET_IRQ_STATUS;
    uint8_t ans[3];
    if (!sx126x_spi_query(&cmd, 1, ans, sizeof(ans))) {
        return false;
    }
    uint16_t status = (ans[1] << 8) | ans[2];
    if (!status) {
        return true;
    }
    /* A callback may start a new transfer and raise another IRQ. */
    if (!clear_irq_status(status)) {
        return false;
    }

    if (status & IRQ_PREAMBLE_DETECTED) {
        radio.crc_error = false;
        notify_medium(CAUSE_PREAMBLE_DETECTED, "PREAMBLE DETECTED");
    }
    if (status & IRQ_HEADER_VALID) {
        notify_medium(CAUSE_HEADER_VALID, "HEADER VALID");
    }
    if (status & IRQ_HEADER_ERR) {
        notify_medium(CAUSE_HEADER_ERR, "HEADER ERR");
    }
    if (status & IRQ_CRC_ERR) {
        radio.crc_error = true;
    }
    if (status & (IRQ_RX_DONE | IRQ_CRC_ERR)) {
        notify_medium(CAUSE_RX_DONE, radio.crc_error ? "CRC ERR" : "RX DONE");
        if (!radio.crc_error && !receive_packet()) {
            return false;
        }
    }
    if (status & IRQ_TX_DONE) {
        notify_medium(CAUSE_TX_DONE, "TX DONE");
        if (radio.callbacks.tx_done && !radio.callbacks.tx_done()) {
            return false;
        }
    }
    return true;
}

bool sx126x_begin(void) {
    radio.crc_error = false;
    radio.rx_remaining = 0;

    uint8_t cmd = CMD_GET_STATUS;
    uint8_t status;
    uint8_t base_addr[] = { CMD_SET_BUFFER_BASE, 0, 0 };
    return sx126x_hw_reset() && sx126x_switch_ant(ANT_OFF) &&
           write_param(CMD_SET_STANDBY, STANDBY_RC) &&
           sx126x_spi_query(&cmd, 1, &status, 1) &&
           (status & STATUS_MODE_MASK) == STATUS_MODE_STDBY_RC &&
           write_param(CMD_SET_PACKET_TYPE, LORA_MODEM) &&
           sx126x_spi_write(base_addr, sizeof(base_addr)) && set_irq_mask();
}

static bool calibrate(void) {
    return write_param(CMD_SET_STANDBY, STANDBY_RC) && write_param(CMD_CALIBRATE, CALIBRATE_ALL);
}

static bool calibrate_image(uint8_t min, uint8_t max) {
    uint8_t msg[] = { CMD_CALIBRATE_IMAGE, min, max };
    return sx126x_spi_write(msg, sizeof(msg));
}

bool sx126x_set_dio3_txco_ctrl(uint8_t voltage, uint16_t delay_ticks) {
    uint8_t msg[] = { CMD_SET_DIO3_TCXO, voltage, 0, delay_ticks >> 8, delay_ticks & 0xFF };
    return sx126x_spi_write(msg, sizeof(msg)) && calibrate();
}

bool sx126x_recalibrate(void) {
    return calibrate() && calibrate_image(radio.calibrate_min, radio.calibrate_max);
}

bool sx126x_set_freq(uint64_t hz) {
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

    uint64_t freq = hz * PLL_SCALE / XTAL_HZ;
    uint8_t msg[] = { CMD_SET_RF_FREQUENCY, (freq >> 24) & 0xFF, (freq >> 16) & 0xFF,
                      (freq >> 8) & 0xFF, freq & 0xFF };
    if (!calibrate_image(bands[i].min, bands[i].max) || !sx126x_spi_write(msg, sizeof(msg))) {
        return false;
    }
    radio.calibrate_min = bands[i].min;
    radio.calibrate_max = bands[i].max;
    return true;
}

bool sx126x_set_tx_power(uint8_t dbm) {
    /* Tuned for E22-...M30S */
    enum { MIN_DBM = 8, MAX_DBM = 30, HIGH_POWER_DBM = 22, PA_GAIN_DB = 17 };
    if (dbm > MAX_DBM) {
        dbm = MAX_DBM;
    } else if (dbm < MIN_DBM) {
        dbm = MIN_DBM;
    }

    /* SX1262 antenna mismatch workaround. Preserve unrelated register bits. */
    uint8_t cmd[] = { CMD_READ_REGISTER, REG_TX_CLAMP_CONFIG >> 8, REG_TX_CLAMP_CONFIG & 0xFF };
    uint8_t ans[2];
    if (!sx126x_spi_query(cmd, sizeof(cmd), ans, sizeof(ans))) return false;
    uint8_t clamp = ans[1] | 0x1E;
    bool high_power = dbm > HIGH_POWER_DBM;
    uint8_t pa_config[] = { CMD_SET_PA_CONFIG, 0x04, 0x07, 0x00, 0x01 };
    uint8_t ocp_param = high_power ? 0x38 : 0x18;
    uint8_t tx_params[] = { CMD_SET_TX_PARAMS, (uint8_t)(dbm - PA_GAIN_DB), PA_RAMP_200_US };
    return write_reg(REG_TX_CLAMP_CONFIG, &clamp, 1) &&
           sx126x_spi_write(pa_config, sizeof(pa_config)) &&
           write_reg(REG_OCP_CONFIGURATION, &ocp_param, 1) &&
           write_param(CMD_SET_REGULATOR, REGULATOR_DCDC) &&
           sx126x_spi_write(tx_params, sizeof(tx_params));
}

bool sx126x_set_lora_modulation(uint8_t sf, bw_t bw, cr_t cr, ldro_t ldro) {
    uint8_t msg[] = { CMD_SET_MODULATION, sf, bw, cr, ldro, 0, 0, 0, 0 };
    uint32_t bw_hz = sx126x_bw_hz(bw);
    if (!bw_hz || !sx126x_spi_write(msg, sizeof(msg))) {
        return false;
    }
    radio.sf = sf;
    radio.cr = cr + LORA_CR_BASE;
    radio.bw_hz = bw_hz;
    return true;
}

bool sx126x_set_lora_packet(header_type_t header, uint8_t preamble_len, uint8_t payload_len, crc_t crc) {
    if (!set_packet_params(preamble_len, header, payload_len, crc)) {
        return false;
    }
    radio.preamble_len = preamble_len;
    radio.header_type = header;
    radio.rx_payload_len = payload_len;
    radio.crc = crc;
    return true;
}

bool sx126x_set_sync_word(uint16_t word) {
    uint8_t msg[] = { word >> 8, word & 0xFF };
    if (word <= 0xFF) {
        msg[0] = (word & 0xF0) | 0x04;
        msg[1] = (word << 4) | 0x04;
    }
    return write_reg(REG_LORA_SYNC_WORD_MSB, msg, sizeof(msg));
}

static bool start_transfer(antenna_t antenna, uint8_t len, uint32_t ticks) {
    uint8_t msg[] = { antenna == ANT_TX ? CMD_SET_TX : CMD_SET_RX,
                      (ticks >> 16) & 0xFF, (ticks >> 8) & 0xFF, ticks & 0xFF };
    if (!set_packet_params(radio.preamble_len, radio.header_type, len, radio.crc) ||
        !sx126x_switch_ant(antenna) || !sx126x_spi_write(msg, sizeof(msg))) {
        return false;
    }
    radio.crc_error = false;
    return true;
}

bool sx126x_transmit(const uint8_t *buf, uint8_t len) {
    uint8_t msg[UINT8_MAX + 2] = { CMD_WRITE_BUFFER, 0 };
    memcpy(msg + 2, buf, len);
    /* Stop continuous RX before writing the shared packet buffer. */
    return write_param(CMD_SET_STANDBY, STANDBY_RC) &&
           sx126x_spi_write(msg, len + 2) && start_transfer(ANT_TX, len, 0);
}

bool sx126x_request(uint32_t timeout_ms) {
    if (timeout_ms == RX_CONTINUOUS) {
        return start_transfer(ANT_RX, radio.rx_payload_len, RX_CONTINUOUS);
    }
    uint32_t ticks = timeout_ms > MAX_TIMEOUT_TICKS / TIMEOUT_TICKS_PER_MS
                     ? RX_SINGLE : timeout_ms * TIMEOUT_TICKS_PER_MS;
    return start_transfer(ANT_RX, radio.rx_payload_len, ticks);
}

bool sx126x_read(uint8_t *buf, uint16_t len) {
    uint8_t cmd[] = { CMD_READ_BUFFER, radio.rx_offset };
    uint8_t ans[UINT8_MAX + 1];
    if (len > radio.rx_remaining || !sx126x_spi_query(cmd, sizeof(cmd), ans, len + 1)) {
        return false;
    }
    memcpy(buf, ans + 1, len);
    radio.rx_offset += len;
    radio.rx_remaining -= len;
    return true;
}

bool sx126x_packet_signal_raw(uint8_t *rssi, int8_t *snr, uint8_t *signal_rssi) {
    uint8_t cmd = CMD_GET_PACKET_STATUS;
    uint8_t ans[4];
    if (!sx126x_spi_query(&cmd, 1, ans, sizeof(ans))) {
        return false;
    }
    *rssi = ans[1];
    *snr = (int8_t)ans[2];
    *signal_rssi = ans[3];
    return true;
}

bool sx126x_current_rssi(int8_t *rssi_dbm) {
    uint8_t cmd = CMD_GET_RSSI;
    uint8_t ans[2];
    if (!sx126x_spi_query(&cmd, 1, ans, sizeof(ans))) {
        return false;
    }
    *rssi_dbm = -ans[1] / 2;
    return true;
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

