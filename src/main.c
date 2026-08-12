/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <unistd.h>
#include <stdio.h>
#include <syslog.h>

#include "config.h"
#include "sx126x.h"
#include "tcp.h"
#include "rnode.h"
#include "queue.h"

int main(int argc, char *argv[]) {
    if (argc != 2) {
        printf("RNode for SPI modules\nUsing: rnode <config_file.yaml>\n");
        return 1;
    }

    openlog("rnode", LOG_PID, LOG_USER);
    setlogmask(LOG_UPTO(LOG_INFO));

    if (!config_load(argv[1])) {
        closelog();
        return 1;
    }

    setlogmask(LOG_UPTO(config->debug ? LOG_DEBUG : LOG_INFO));
    syslog(LOG_INFO, "Logging level set to %s", config->debug ? "debug" : "info");
    syslog(LOG_DEBUG, "Configuration loaded from '%s'", argv[1]);
    syslog(LOG_DEBUG,
           "Configuration: SPI=%s, CS=%u:%u, RST=%u:%u, BUSY=%u:%u, DIO1=%u:%u, TX_EN=%u:%u, RX_EN=%u:%u, TCP=%u",
           config->spi,
           (unsigned int) config->cs.port, (unsigned int) config->cs.pin,
           (unsigned int) config->rst.port, (unsigned int) config->rst.pin,
           (unsigned int) config->busy.port, (unsigned int) config->busy.pin,
           (unsigned int) config->dio1.port, (unsigned int) config->dio1.pin,
           (unsigned int) config->tx_en.port, (unsigned int) config->tx_en.pin,
           (unsigned int) config->rx_en.port, (unsigned int) config->rx_en.pin,
           (unsigned int) config->tcp_port);

    if (!sx126x_init_spi(config->spi, config->cs.port, config->cs.pin)) {
        syslog(LOG_ERR, "SPI initialization failed");
        return 1;
    }

    if (!sx126x_init_rst(config->rst.port, config->rst.pin)) {
        syslog(LOG_ERR, "RST GPIO initialization failed");
        return 1;
    }

    if (!sx126x_init_busy(config->busy.port, config->busy.pin)) {
        syslog(LOG_ERR, "BUSY GPIO initialization failed");
        return 1;
    }

    if (!sx126x_init_dio1(config->dio1.port, config->dio1.pin)) {
        syslog(LOG_ERR, "DIO1 GPIO initialization failed");
        return 1;
    }

    if (!sx126x_init_tx_en(config->tx_en.port, config->tx_en.pin)) {
        syslog(LOG_ERR, "TX_EN GPIO initialization failed");
        return 1;
    }

    if (!sx126x_init_rx_en(config->rx_en.port, config->rx_en.pin)) {
        syslog(LOG_ERR, "RX_EN GPIO initialization failed");
        return 1;
    }

    syslog(LOG_DEBUG, "Hardware initialized; starting queue and TCP server");
    queue_init();
    tcp_init(config->tcp_port);

    sx126x_set_rx_done_callback(rnode_rx_done);
    sx126x_set_tx_done_callback(rnode_tx_done);
    sx126x_set_medium_callback(queue_medium_state);
    sx126x_set_timeout_callback(rnode_start);
    syslog(LOG_DEBUG, "Radio callbacks registered");

    queue_medium_state(CAUSE_INIT);

    syslog(LOG_INFO, "RNode started");

    while (true) {
        tcp_read();
    }

    return 0;
}
