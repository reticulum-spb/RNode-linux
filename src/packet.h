/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PACKET_FRAME_MAX    255
#define PACKET_HEADER_LEN   1
#define FRAME_DATA_MAX      (PACKET_FRAME_MAX - PACKET_HEADER_LEN)
#define PACKET_DATA_MAX     (2 * FRAME_DATA_MAX)

typedef struct {
    uint8_t data[PACKET_FRAME_MAX];
    uint8_t len;
} packet_frame_t;

typedef struct {
    const uint8_t *data;
    size_t len;
} packet_view_t;

/* A zero length in second means the packet fits in one frame. */
bool packet_encode(const uint8_t *data, size_t len, packet_frame_t *first, packet_frame_t *second);

/* Borrows the frame or the reassembly buffer until the next call. */
packet_view_t packet_decode(const uint8_t *frame, size_t len);
void packet_reset(void);
