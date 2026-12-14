/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "csma.h"

void rnode_command(uint8_t cmd, const uint8_t *data, size_t len);

void rnode_start(void);
uint32_t rnode_to_air(const uint8_t *buf, size_t len);
void rnode_tx_done(void);
void rnode_rx_done(uint16_t len);

void rnode_send_stat_csma(const csma_cw_t *cw);
void rnode_send_stat_channel(const csma_channel_t *channel);
