/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef void (*tcp_receive_t)(const uint8_t *buf, size_t len);

bool tcp_init(uint32_t port);
struct pollfd tcp_pollfd(void);
bool tcp_process(struct pollfd ready, tcp_receive_t receive, void (*connected)(void));
void tcp_send(const uint8_t *buf, size_t len);
