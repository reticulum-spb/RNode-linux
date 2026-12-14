/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <string.h>

#include "queue.h"

#define TX_QUEUE_CAPACITY 64

static struct {
    size_t len;
    uint8_t data[PACKET_DATA_MAX];
} packets[TX_QUEUE_CAPACITY];

static size_t head, count;

bool queue_empty(void) {
    return count == 0;
}

bool queue_push(const uint8_t *data, size_t len) {
    if (count == TX_QUEUE_CAPACITY || !len || len > PACKET_DATA_MAX) {
        return false;
    }

    size_t tail = (head + count) % TX_QUEUE_CAPACITY;
    memcpy(packets[tail].data, data, len);
    packets[tail].len = len;
    count++;
    return true;
}

packet_view_t queue_pop(void) {
    if (queue_empty()) {
        return (packet_view_t){0};
    }

    packet_view_t packet = { packets[head].data, packets[head].len };
    head = (head + 1) % TX_QUEUE_CAPACITY;
    count--;
    return packet;
}
