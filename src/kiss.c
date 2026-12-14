/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdbool.h>
#include "kiss.h"
#include "rnode.h"
#include "tcp.h"

#define FEND                0xC0
#define FESC                0xDB
#define TFEND               0xDC
#define TFESC               0xDD

static uint8_t  buf_in[MTU];
static size_t   len_in = 0;
static bool     sync = false;
static bool     escape = false;

void kiss_reset(void) {
    len_in = 0;
    sync = false;
    escape = false;
}

void kiss_decode(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = buf[i];

        if (byte == FEND) {
            if (sync && len_in > 0) {
                rnode_from_channel(buf_in, len_in);
            }
            len_in = 0;
            sync = true;
            escape = false;
        } else if (sync) {
            if (byte == FESC) {
                escape = true;
            } else {
                if (escape) {
                    if (byte == TFEND) {
                        byte = FEND;
                    }
                    if (byte == TFESC) {
                        byte = FESC;
                    }
                    escape = false;
                }
                if (len_in >= sizeof(buf_in)) {
                    kiss_reset();
                    continue;
                }
                buf_in[len_in++] = byte;
            }
        }
    }
}

void kiss_encode(const uint8_t *buf, size_t len) {
    if (len > MTU) {
        return;
    }

    uint8_t buf_out[2 * MTU + 2];
    size_t index = 0;

    buf_out[index] = FEND;
    index++;

    for (size_t i = 0; i < len; i++) {
        uint8_t x = buf[i];

        if (x == FEND) {
            buf_out[index] = FESC;      index++;
            buf_out[index] = TFEND;     index++;
        } else if (x == FESC) {
            buf_out[index] = FESC;      index++;
            buf_out[index] = TFESC;     index++;
        } else {
            buf_out[index] = x;         index++;
        }
    }

    buf_out[index] = FEND;
    index++;

    tcp_send(buf_out, index);
}
