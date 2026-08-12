#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <syslog.h>
#include <time.h>

#include "util.h"

#define LOG_HEX_BYTES_PER_LINE 32

void dump(char *label, const uint8_t *buf, size_t len) {
    printf("%s %zu: ", label, len);

    for (size_t i = 0; i < len; i++)
        printf("%02X ", buf[i]);

    printf("\n");
}

void log_debug_buffer(const char *label, const uint8_t *buf, size_t len) {
    static const char hex_digits[] = "0123456789ABCDEF";

    if ((setlogmask(0) & LOG_MASK(LOG_DEBUG)) == 0) {
        return;
    }

    if (len == 0) {
        syslog(LOG_DEBUG, "%s (0 bytes): <empty>", label);
        return;
    }

    if (buf == NULL) {
        syslog(LOG_DEBUG, "%s (%zu bytes): <null buffer>", label, len);
        return;
    }

    for (size_t offset = 0; offset < len; offset += LOG_HEX_BYTES_PER_LINE) {
        size_t chunk_len = len - offset;

        if (chunk_len > LOG_HEX_BYTES_PER_LINE) {
            chunk_len = LOG_HEX_BYTES_PER_LINE;
        }

        char line[LOG_HEX_BYTES_PER_LINE * 3];
        size_t position = 0;

        for (size_t i = 0; i < chunk_len; i++) {
            uint8_t byte = buf[offset + i];

            if (i > 0) {
                line[position++] = ' ';
            }

            line[position++] = hex_digits[byte >> 4];
            line[position++] = hex_digits[byte & 0x0F];
        }

        line[position] = '\0';
        syslog(LOG_DEBUG, "%s: bytes %zu-%zu of %zu: %s",
               label, offset, offset + chunk_len - 1, len, line);
    }
}

uint64_t get_time() {
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);

    uint64_t usec = (uint64_t) now.tv_sec * 1000000L + now.tv_nsec / 1000;

    return usec / 1000;
}
