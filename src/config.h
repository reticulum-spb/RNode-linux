/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stdint.h>

#include "sx126x.h"

typedef struct {
    sx126x_config_t radio;
    uint32_t tcp_port;
} config_t;

config_t *config_load(const char *filename);
void config_free(config_t *config);
