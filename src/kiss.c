/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include "kiss.h"

#define FEND    0xC0
#define FESC    0xDB
#define TFEND   0xDC
#define TFESC   0xDD

static kiss_output_t send_frame;

void kiss_init(kiss_output_t output) {
    send_frame = output;
}

void kiss_decode(kiss_decoder_t *decoder, const uint8_t *buf, size_t len, kiss_command_t command) {
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = buf[i];

        if (byte == FEND) {
            if (decoder->len) {
                command(decoder->buf[0], decoder->buf + 1, decoder->len - 1);
            }
            decoder->len = 0;
            decoder->state = KISS_FRAME;
            continue;
        }
        if (decoder->state == KISS_WAIT) {
            continue;
        }
        if (byte == FESC) {
            decoder->state = KISS_ESCAPE;
            continue;
        }
        if (decoder->state == KISS_ESCAPE) {
            if (byte == TFEND) byte = FEND;
            if (byte == TFESC) byte = FESC;
            decoder->state = KISS_FRAME;
        }

        if (decoder->len == sizeof(decoder->buf)) {
            decoder->len = 0;
            decoder->state = KISS_WAIT;
            continue;
        }
        decoder->buf[decoder->len++] = byte;
    }
}

static uint8_t *put_byte(uint8_t *out, uint8_t byte) {
    if (byte == FEND || byte == FESC) {
        *out++ = FESC;
        byte = byte == FEND ? TFEND : TFESC;
    }
    *out++ = byte;
    return out;
}

void kiss_send(uint8_t cmd, const uint8_t *data, size_t len) {
    if (!send_frame || len >= KISS_MTU) {
        return;
    }

    uint8_t frame[2 * KISS_MTU + 2];
    frame[0] = FEND;
    uint8_t *out = put_byte(frame + 1, cmd);
    for (size_t i = 0; i < len; i++) {
        out = put_byte(out, data[i]);
    }
    *out++ = FEND;
    send_frame(frame, out - frame);
}

void kiss_send_u8(uint8_t cmd, uint8_t value) {
    kiss_send(cmd, &value, sizeof(value));
}

void kiss_send_u32(uint8_t cmd, uint32_t value) {
    uint8_t data[] = { value >> 24, value >> 16, value >> 8, value };
    kiss_send(cmd, data, sizeof(data));
}
