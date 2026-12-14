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

typedef void (*kiss_output_t)(const uint8_t *buf, size_t len);
typedef void (*kiss_command_t)(uint8_t cmd, const uint8_t *data, size_t len);

void kiss_init(kiss_output_t output);
void kiss_decode(kiss_decoder_t *decoder, const uint8_t *buf, size_t len, kiss_command_t command);
void kiss_send(uint8_t cmd, const uint8_t *data, size_t len);
void kiss_send_u8(uint8_t cmd, uint8_t value);
void kiss_send_u32(uint8_t cmd, uint32_t value);
