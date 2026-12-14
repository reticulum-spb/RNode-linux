/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stddef.h>

#include "sx126x.h"

bool rnode_init(const sx126x_config_t *hardware);
void rnode_command(uint8_t cmd, const uint8_t *data, size_t len);
