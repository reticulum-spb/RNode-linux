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
#include <stdio.h>
#include <sys/ioctl.h>
#include <syslog.h>
#include <unistd.h>

#include "linux.h"

enum {
    SPI_SPEED_HZ = 1000000,
    RESET_DELAY_US = 10000,
    ANT_SWITCH_US = 100,
    TX_ENABLE_US = 2000,
    BUSY_POLL_US = 1000,
    BUSY_TIMEOUT_US = 100000
};

enum gpio_id { CS, RST, BUSY, DIO1, TX_EN, RX_EN, GPIO_COUNT };

static struct {
    int spi_fd;
    struct gpiod_line_request *lines[GPIO_COUNT];
    const char *names[GPIO_COUNT];
    struct gpiod_edge_event_buffer *events;
} hw;

static bool request_gpio(enum gpio_id id, sx126x_gpio_t pin, const char *name) {
    char path[32];
    snprintf(path, sizeof(path), "/dev/gpiochip%u", pin.port);
    struct gpiod_chip *chip = gpiod_chip_open(path);
    if (!chip) {
        syslog(LOG_ERR, "Cannot open GPIO chip for %s %i:%i: %m", name, pin.port, pin.pin);
        return false;
    }

    struct gpiod_request_config *request = gpiod_request_config_new();
    struct gpiod_line_config *config = gpiod_line_config_new();
    struct gpiod_line_settings *settings = gpiod_line_settings_new();
    unsigned int offset = pin.pin;
    if (!request || !config || !settings) {
        goto out;
    }
    gpiod_request_config_set_consumer(request, name);
    if (id == BUSY || id == DIO1) {
        gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_INPUT);
        if (id == DIO1) {
            gpiod_line_settings_set_edge_detection(settings, GPIOD_LINE_EDGE_RISING);
        }
    } else {
        enum gpiod_line_value initial = id == CS ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE;
        gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_OUTPUT);
        gpiod_line_settings_set_output_value(settings, initial);
    }
    if (gpiod_line_config_add_line_settings(config, &offset, 1, settings) == 0) {
        hw.lines[id] = gpiod_chip_request_lines(chip, request, config);
        hw.names[id] = name;
    }
out:
    if (!hw.lines[id]) {
        syslog(LOG_ERR, "Cannot request %s GPIO %i:%i: %m", name, pin.port, pin.pin);
    }
    if (settings) gpiod_line_settings_free(settings);
    if (config) gpiod_line_config_free(config);
    if (request) gpiod_request_config_free(request);
    gpiod_chip_close(chip);
    return hw.lines[id] != NULL;
}

bool sx126x_init(const sx126x_config_t *config) {
    hw.spi_fd = open(config->spi, O_RDWR);
    if (hw.spi_fd < 0) {
        syslog(LOG_ERR, "Cannot open SPI %s: %m", config->spi);
        return false;
    }

    hw.events = gpiod_edge_event_buffer_new(1);
    if (!hw.events) {
        syslog(LOG_ERR, "Cannot allocate DIO1 event buffer: %m");
        close(hw.spi_fd);
        return false;
    }
    if (request_gpio(CS, config->cs, "sx126x_cs") &&
        request_gpio(RST, config->rst, "sx126x_rst") &&
        request_gpio(BUSY, config->busy, "sx126x_busy") &&
        request_gpio(DIO1, config->dio1, "sx126x_dio1") &&
        request_gpio(TX_EN, config->tx_en, "sx126x_tx_en") &&
        request_gpio(RX_EN, config->rx_en, "sx126x_rx_en") &&
        sx126x_irq_fd() >= 0) {
        return true;
    }

    for (int i = 0; i < GPIO_COUNT; ++i) {
        if (hw.lines[i]) {
            gpiod_line_request_release(hw.lines[i]);
            hw.lines[i] = NULL;
        }
    }
    gpiod_edge_event_buffer_free(hw.events);
    hw.events = NULL;
    close(hw.spi_fd);
    return false;
}

int sx126x_irq_fd(void) {
    int fd = gpiod_line_request_get_fd(hw.lines[DIO1]);
    if (fd < 0) {
        syslog(LOG_ERR, "Cannot get DIO1 event fd: %m");
    }
    return fd;
}

bool sx126x_read_irq_event(void) {
    int count = gpiod_line_request_read_edge_events(hw.lines[DIO1], hw.events, 1);
    if (count < 0) {
        syslog(LOG_ERR, "Cannot read DIO1: %m");
    }
    return count == 1;
}

static bool set_gpio(enum gpio_id id, enum gpiod_line_value value) {
    if (gpiod_line_request_set_values(hw.lines[id], &value) < 0) {
        syslog(LOG_ERR, "Cannot set GPIO %s: %m", hw.names[id]);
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
        enum gpiod_line_value busy;
        if (gpiod_line_request_get_values(hw.lines[BUSY], &busy) < 0) {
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
    if (!set_gpio(tx ? TX_EN : RX_EN, 1)) {
        return false;
    }
    /* E22-900M30S requires 2 ms after TXEN rises before transmission. */
    if (tx) usleep(TX_ENABLE_US);
    return true;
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
