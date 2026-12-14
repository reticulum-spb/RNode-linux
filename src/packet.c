/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdlib.h>
#include <string.h>

#include "packet.h"

#define SEQ_MASK        0xF0
#define SEQ_UNSET       0xFF
#define FLAG_SPLIT      0x01

static struct {
    uint8_t data[PACKET_DATA_MAX];
    size_t len;
    uint8_t seq;
} rx = { .seq = SEQ_UNSET };

void packet_reset(void) {
    rx.seq = SEQ_UNSET;
    rx.len = 0;
}

static void make_frame(packet_frame_t *frame, uint8_t header, const uint8_t *data, size_t len) {
    frame->data[0] = header;
    memcpy(frame->data + PACKET_HEADER_LEN, data, len);
    frame->len = len + PACKET_HEADER_LEN;
}

bool packet_encode(const uint8_t *data, size_t len, packet_frame_t *first, packet_frame_t *second) {
    if (len == 0 || len > PACKET_DATA_MAX) {
        return false;
    }

    uint8_t header = random() & SEQ_MASK;
    second->len = 0;
    if (len > FRAME_DATA_MAX) {
        header |= FLAG_SPLIT;
        make_frame(second, header, data + FRAME_DATA_MAX, len - FRAME_DATA_MAX);
        len = FRAME_DATA_MAX;
    }
    make_frame(first, header, data, len);
    return true;
}

packet_view_t packet_decode(const uint8_t *frame, size_t len) {
    if (len == 0 || len > PACKET_FRAME_MAX) {
        return (packet_view_t){0};
    }

    uint8_t header = *frame++;
    uint8_t seq = header & SEQ_MASK;
    len--;

    if (!(header & FLAG_SPLIT)) {
        rx.seq = SEQ_UNSET;
        return (packet_view_t){frame, len};
    }

    if (rx.seq != seq) {
        memcpy(rx.data, frame, len);
        rx.len = len;
        rx.seq = seq;
        return (packet_view_t){0};
    }

    memcpy(rx.data + rx.len, frame, len);
    rx.seq = SEQ_UNSET;
    return (packet_view_t){rx.data, rx.len + len};
}
