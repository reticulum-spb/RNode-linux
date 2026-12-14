/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include "csma.h"
#include "packet.h"
#include "sx126x.h"

typedef struct {
    uint32_t freq_hz;
    bw_t bw;
    cr_t cr;
    uint8_t tx_power_dbm;
    uint8_t sf;
} radio_settings_t;

typedef enum {
    RADIO_INIT_FAILED,
    RADIO_TX_FAILED,
    RADIO_TIMEOUT,
} radio_error_t;

typedef struct {
    void (*received)(uint8_t rssi, int8_t snr, packet_view_t packet);
    void (*stats)(csma_cw_t window, csma_channel_t channel);
    void (*error)(radio_error_t error);
} radio_callbacks_t;

bool radio_init(const sx126x_config_t *hardware, radio_callbacks_t callbacks);
bool radio_start(const radio_settings_t *settings);

int radio_irq_fd(void);
int radio_timeout_ms(void);
void radio_handle_irq(void);
void radio_tick(void);
