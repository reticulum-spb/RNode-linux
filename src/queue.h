/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include "packet.h"

bool queue_empty(void);
bool queue_push(const uint8_t *data, size_t len);

/* A popped packet remains valid until the next push. */
packet_view_t queue_pop(void);
