/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdbool.h>
#include <stdio.h>
#include <syslog.h>

#include "config.h"
#include "queue.h"
#include "rnode.h"
#include "sx126x.h"
#include "tcp.h"

static bool init_hardware(const config_t *cfg) {
    return sx126x_init_spi(cfg->spi, cfg->cs.port, cfg->cs.pin)
        && sx126x_init_rst(cfg->rst.port, cfg->rst.pin)
        && sx126x_init_busy(cfg->busy.port, cfg->busy.pin)
        && sx126x_init_dio1(cfg->dio1.port, cfg->dio1.pin)
        && sx126x_init_tx_en(cfg->tx_en.port, cfg->tx_en.pin)
        && sx126x_init_rx_en(cfg->rx_en.port, cfg->rx_en.pin);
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

    sx126x_set_callbacks((sx126x_callbacks_t) {
        .rx_done = rnode_rx_done,
        .tx_done = rnode_tx_done,
        .medium = queue_medium_state,
        .timeout = rnode_start,
    });

    if (!init_hardware(config)) {
        config_free(config);
        return 1;
    }

    tcp_init(config->tcp_port);
    config_free(config);
    if (!queue_init()) {
        return 1;
    }

    syslog(LOG_INFO, "Start");
    while (true) {
        tcp_read();
    }
}
