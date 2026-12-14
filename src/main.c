/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <syslog.h>

#include "config.h"
#include "kiss.h"
#include "radio.h"
#include "rnode.h"
#include "tcp.h"

static kiss_decoder_t decoder;

static void connected(void) {
    decoder = (kiss_decoder_t){0};
}

static void receive_bytes(const uint8_t *buf, size_t len) {
    kiss_decode(&decoder, buf, len, rnode_command);
}

static int run(void) {
    for (;;) {
        struct pollfd fds[] = {
            { .fd = radio_irq_fd(), .events = POLLIN },
            tcp_pollfd(),
        };

        if (poll(fds, sizeof(fds) / sizeof(fds[0]), radio_timeout_ms()) < 0) {
            if (errno == EINTR) continue;
            syslog(LOG_ERR, "poll: %m");
            return 1;
        }

        /* Apply medium changes before considering any queued transmissions. */
        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            syslog(LOG_ERR, "DIO1 unavailable");
            return 1;
        }
        if (fds[0].revents & POLLIN) {
            radio_handle_irq();
        }
        if (fds[1].revents && !tcp_process(fds[1], receive_bytes, connected)) {
            return 1;
        }
        radio_tick();
    }
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <config_file.yaml>\n", argv[0]);
        return 1;
    }

    openlog("rnode", LOG_PID, LOG_USER);
    config_t *config = config_load(argv[1]);
    if (!config) {
        return 1;
    }

    kiss_init(tcp_send);
    bool ready = rnode_init(&config->radio) && tcp_init(config->tcp_port);
    config_free(config);
    if (!ready) {
        return 1;
    }

    syslog(LOG_INFO, "Start");
    return run();
}
