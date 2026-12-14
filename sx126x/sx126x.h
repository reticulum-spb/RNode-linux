/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  SX126x
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    DIO3_OUTPUT_1_6 = 0x00,
    DIO3_OUTPUT_1_7 = 0x01,
    DIO3_OUTPUT_1_8 = 0x02,
    DIO3_OUTPUT_2_2 = 0x03
} dio3_voltage_t;

typedef enum {
    TXCO_DELAY_2_5  = 0x0140,
    TXCO_DELAY_5    = 0x0280,
    TXCO_DELAY_10   = 0x0560
} dio3_delay_t;

typedef enum {
    HEADER_EXPLICIT = 0x00,
    HEADER_IMPLICIT = 0x01
} header_type_t;

typedef enum {
    CRC_OFF = 0x00,
    CRC_ON  = 0x01
} crc_t;

typedef enum {
    BW_7800                 = 0x00,
    BW_10400                = 0x08,
    BW_15600                = 0x01,
    BW_20800                = 0x09,
    BW_31250                = 0x02,
    BW_41700                = 0x0A,
    BW_62500                = 0x03,
    BW_125000               = 0x04,
    BW_250000               = 0x05,
    BW_500000               = 0x06,
} bw_t;

/* LoRa coding rate is 4 / (4 + register value). */
#define LORA_CR_BASE 4

typedef enum {
    CR_4_4                  = 0x00,
    CR_4_5                  = 0x01,
    CR_4_6                  = 0x02,
    CR_4_7                  = 0x03,
    CR_4_8                  = 0x04,
} cr_t;

typedef enum {
    LDRO_OFF                = 0x00,
    LDRO_ON                 = 0x01
} ldro_t;

typedef enum {
    RX_SINGLE               = 0x000000,
    RX_CONTINUOUS           = 0xFFFFFF
} rx_timeout_t;

typedef enum {
    CAUSE_INIT = 0,
    CAUSE_PREAMBLE_DETECTED,
    CAUSE_HEADER_VALID,
    CAUSE_HEADER_ERR,
    CAUSE_RX_DONE,
    CAUSE_TX_DONE
} cause_medium_t;

typedef struct {
    uint8_t port, pin;
} sx126x_gpio_t;

typedef struct {
    const char *spi;
    sx126x_gpio_t cs, rst, busy, dio1, rx_en, tx_en;
} sx126x_config_t;

typedef struct {
    bool (*rx_done)(uint16_t len);
    bool (*tx_done)(void);
    void (*medium)(cause_medium_t cause);
} sx126x_callbacks_t;

bool sx126x_bw_from_hz(uint32_t hz, bw_t *bw);
uint32_t sx126x_bw_hz(bw_t bw);

bool sx126x_init(const sx126x_config_t *config);
void sx126x_set_callbacks(sx126x_callbacks_t callbacks);
int sx126x_irq_fd(void);
/* Consume one rising edge after poll() reports POLLIN. */
bool sx126x_handle_irq(void);

bool sx126x_begin(void);
bool sx126x_set_dio3_txco_ctrl(uint8_t voltage, uint16_t delay_ticks);
bool sx126x_set_freq(uint64_t hz);
bool sx126x_set_tx_power(uint8_t dbm);
bool sx126x_set_lora_modulation(uint8_t sf, bw_t bw, cr_t cr, ldro_t ldro);
bool sx126x_set_lora_packet(header_type_t header, uint8_t preamble_len, uint8_t payload_len, crc_t crc);
bool sx126x_set_sync_word(uint16_t word);
bool sx126x_recalibrate(void);

bool sx126x_transmit(const uint8_t *buf, uint8_t len);
bool sx126x_request(uint32_t timeout_ms);
bool sx126x_read(uint8_t *buf, uint16_t len);
bool sx126x_packet_signal_raw(uint8_t *rssi, int8_t *snr, uint8_t *signal_rssi);
bool sx126x_current_rssi(int8_t *rssi_dbm);
uint32_t sx126x_air_time(uint16_t len, uint32_t *preamble_ms, uint32_t *data_ms);
