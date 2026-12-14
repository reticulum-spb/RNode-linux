/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  SX126x
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <fcntl.h>
#include <gpiod.h>
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <syslog.h>
#include <unistd.h>

#include "linux.h"

enum {
    SPI_SPEED_HZ = 1000000,
    RESET_DELAY_US = 10000,
    ANT_SWITCH_US = 100,
    BUSY_POLL_US = 1000,
    BUSY_TIMEOUT_US = 100000
};

enum gpio_id { CS, RST, BUSY, DIO1, TX_EN, RX_EN, GPIO_COUNT };

static struct {
    int spi_fd;
    struct gpiod_chip *chips[GPIO_COUNT];
    struct gpiod_line *lines[GPIO_COUNT];
} hw;

static bool request_gpio(enum gpio_id id, sx126x_gpio_t pin, const char *name, int type, int initial) {
    const struct gpiod_line_request_config config = {
        .consumer = name,
        .request_type = type,
    };
    hw.chips[id] = gpiod_chip_open_by_number(pin.port);
    if (!hw.chips[id]) {
        syslog(LOG_ERR, "Cannot open GPIO chip for %s %i:%i: %m", name, pin.port, pin.pin);
        return false;
    }
    hw.lines[id] = gpiod_chip_get_line(hw.chips[id], pin.pin);
    if (!hw.lines[id] || gpiod_line_request(hw.lines[id], &config, initial) < 0) {
        syslog(LOG_ERR, "Cannot request %s GPIO %i:%i: %m", name, pin.port, pin.pin);
        return false;
    }
    return true;
}

bool sx126x_init(const sx126x_config_t *config) {
    hw.spi_fd = open(config->spi, O_RDWR);
    if (hw.spi_fd < 0) {
        syslog(LOG_ERR, "Cannot open SPI %s: %m", config->spi);
        return false;
    }

    const int output = GPIOD_LINE_REQUEST_DIRECTION_OUTPUT;
    if (request_gpio(CS, config->cs, "sx126x_cs", output, 1) &&
        request_gpio(RST, config->rst, "sx126x_rst", output, 0) &&
        request_gpio(BUSY, config->busy, "sx126x_busy", GPIOD_LINE_REQUEST_DIRECTION_INPUT, 0) &&
        request_gpio(DIO1, config->dio1, "sx126x_dio1", GPIOD_LINE_REQUEST_EVENT_RISING_EDGE, 0) &&
        request_gpio(TX_EN, config->tx_en, "sx126x_tx_en", output, 0) &&
        request_gpio(RX_EN, config->rx_en, "sx126x_rx_en", output, 0) &&
        sx126x_irq_fd() >= 0) {
        return true;
    }

    for (int i = 0; i < GPIO_COUNT; ++i) {
        if (hw.chips[i]) {
            gpiod_chip_close(hw.chips[i]);
            hw.chips[i] = NULL;
            hw.lines[i] = NULL;
        }
    }
    close(hw.spi_fd);
    return false;
}

int sx126x_irq_fd(void) {
    int fd = gpiod_line_event_get_fd(hw.lines[DIO1]);
    if (fd < 0) {
        syslog(LOG_ERR, "Cannot get DIO1 event fd: %m");
    }
    return fd;
}

bool sx126x_read_irq_event(void) {
    struct gpiod_line_event event;
    if (gpiod_line_event_read(hw.lines[DIO1], &event) < 0) {
        syslog(LOG_ERR, "Cannot read DIO1: %m");
        return false;
    }
    return event.event_type == GPIOD_LINE_EVENT_RISING_EDGE;
}

static bool set_gpio(enum gpio_id id, int value) {
    if (gpiod_line_set_value(hw.lines[id], value) < 0) {
        syslog(LOG_ERR, "Cannot set GPIO %s: %m", gpiod_line_consumer(hw.lines[id]));
        return false;
    }
    return true;
}

bool sx126x_hw_reset(void) {
    if (!set_gpio(RST, 0)) {
        return false;
    }
    usleep(RESET_DELAY_US);
    if (!set_gpio(RST, 1)) {
        return false;
    }
    usleep(RESET_DELAY_US);
    return true;
}

static bool wait_on_busy(void) {
    for (unsigned elapsed = 0; elapsed <= BUSY_TIMEOUT_US; elapsed += BUSY_POLL_US) {
        int busy = gpiod_line_get_value(hw.lines[BUSY]);
        if (busy < 0) {
            syslog(LOG_ERR, "Cannot read BUSY: %m");
            return false;
        }
        if (!busy) {
            return true;
        }
        usleep(BUSY_POLL_US);
    }
    syslog(LOG_ERR, "BUSY timeout");
    return false;
}

bool sx126x_switch_ant(antenna_t antenna) {
    if (antenna == ANT_OFF) {
        return set_gpio(RX_EN, 0) && set_gpio(TX_EN, 0);
    }
    bool tx = antenna == ANT_TX;
    if (!set_gpio(tx ? RX_EN : TX_EN, 0)) {
        return false;
    }
    usleep(ANT_SWITCH_US);
    return set_gpio(tx ? TX_EN : RX_EN, 1);
}

static bool spi_transfer(struct spi_ioc_transfer *parts, size_t count) {
    size_t expected = 0;
    for (size_t i = 0; i < count; ++i) {
        parts[i].speed_hz = SPI_SPEED_HZ;
        parts[i].bits_per_word = 8;
        expected += parts[i].len;
    }
    if (!wait_on_busy() || !set_gpio(CS, 0)) {
        return false;
    }
    int result = ioctl(hw.spi_fd, SPI_IOC_MESSAGE(count), parts);
    if (!set_gpio(CS, 1)) {
        return false;
    }
    if (result < 0) {
        syslog(LOG_ERR, "SPI transfer failed: %m");
        return false;
    }
    if ((size_t)result != expected) {
        syslog(LOG_ERR, "Short SPI transfer: %d of %zu bytes", result, expected);
        return false;
    }
    return true;
}

bool sx126x_spi_write(const uint8_t *tx, size_t len) {
    struct spi_ioc_transfer part = {
        .tx_buf = (uintptr_t)tx, .len = len,
    };
    return spi_transfer(&part, 1);
}

bool sx126x_spi_query(const uint8_t *cmd, size_t cmd_len, uint8_t *rx, size_t rx_len) {
    struct spi_ioc_transfer parts[] = {
        { .tx_buf = (uintptr_t)cmd, .len = cmd_len },
        { .rx_buf = (uintptr_t)rx, .len = rx_len },
    };
    return spi_transfer(parts, 2);
}
