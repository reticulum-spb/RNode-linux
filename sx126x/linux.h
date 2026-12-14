/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  SX126x
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stddef.h>
#include "sx126x.h"

typedef enum { ANT_OFF, ANT_RX, ANT_TX } antenna_t;

bool sx126x_hw_reset(void);
bool sx126x_read_irq_event(void);
bool sx126x_switch_ant(antenna_t antenna);
bool sx126x_spi_write(const uint8_t *tx, size_t len);
bool sx126x_spi_query(const uint8_t *cmd, size_t cmd_len, uint8_t *rx, size_t rx_len);
