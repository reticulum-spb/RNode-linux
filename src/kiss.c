/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdbool.h>
#include <syslog.h>
#include "kiss.h"
#include "rnode.h"
#include "tcp.h"
#include "util.h"

#define FEND                0xC0
#define FESC                0xDB
#define TFEND               0xDC
#define TFESC               0xDD

static uint8_t  buf_in[MTU];
static size_t   len_in = 0;
static bool     sync = false;
static bool     escape = false;

static uint8_t  buf_out[MTU * 2 + 2];

void kiss_decode(const uint8_t *buf, size_t len) {
    syslog(LOG_DEBUG, "KISS: decoding %zu bytes (synchronized=%s, buffered=%zu)",
           len, sync ? "yes" : "no", len_in);

    for (size_t i = 0; i < len; i++) {
        uint8_t byte = buf[i];

        if (byte == FEND) {
            if (sync && len_in > 0) {
                syslog(LOG_DEBUG, "KISS: decoded frame command=0x%02X payload=%zu bytes",
                       (unsigned int) buf_in[0], len_in - 1);
                log_debug_buffer("KISS RX payload", &buf_in[1], len_in - 1);
                rnode_from_channel(buf_in, len_in);
            }
            len_in = 0;
            sync = true;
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
                    if (byte != FEND && byte != FESC) {
                        syslog(LOG_DEBUG, "KISS: non-standard escape byte 0x%02X",
                               (unsigned int) byte);
                    }
                    escape = false;
                }
                buf_in[len_in] = byte;
                len_in++;

                if (len_in >= sizeof(buf_in)) {
                    syslog(LOG_WARNING, "KISS: input frame exceeded %zu bytes and was discarded",
                           sizeof(buf_in));
                    len_in = 0;
                    escape = false;
                    sync = false;

                    return;
                }
            }
        }
    }
}

void kiss_encode(const uint8_t *buf, size_t len) {
    size_t index = 0;

    if (len > MTU) {
        syslog(LOG_WARNING, "KISS: refusing to encode oversized %zu-byte frame", len);
        return;
    }

    if (len > 0) {
        syslog(LOG_DEBUG, "KISS: encoding frame command=0x%02X payload=%zu bytes",
               (unsigned int) buf[0], len - 1);
        log_debug_buffer("KISS TX payload", &buf[1], len - 1);
    } else {
        syslog(LOG_DEBUG, "KISS: encoding empty frame");
    }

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

    syslog(LOG_DEBUG, "KISS: encoded frame is %zu bytes", index);
    tcp_send(buf_out, index);
}
