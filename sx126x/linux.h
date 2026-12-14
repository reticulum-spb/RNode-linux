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

void sx126x_hw_reset(void);
void sx126x_wait_on_busy(void);
void sx126x_switch_ant(state_t state);

bool sx126x_spi_write(const uint8_t *tx, size_t len);
bool sx126x_spi_exchange(const uint8_t *tx, uint8_t *rx, size_t len);
bool sx126x_spi_query(const uint8_t *cmd, size_t cmd_len, uint8_t *rx, size_t rx_len);

/* Events delivered by the Linux driver to the radio protocol. */
void sx126x_handle_irq(void);
void sx126x_handle_timeout(void);
