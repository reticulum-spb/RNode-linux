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

#define KISS_MTU 1024

typedef struct {
    uint8_t buf[KISS_MTU];
    size_t len;
    enum { KISS_WAIT, KISS_FRAME, KISS_ESCAPE } state;
} kiss_decoder_t;

void kiss_decode(kiss_decoder_t *decoder, const uint8_t *buf, size_t len);
void kiss_send(uint8_t cmd, const uint8_t *data, size_t len);
void kiss_send_u8(uint8_t cmd, uint8_t value);
void kiss_send_u32(uint8_t cmd, uint32_t value);
