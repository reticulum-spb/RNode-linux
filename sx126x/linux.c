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
#include <pthread.h>
#include <string.h>
#include <sys/ioctl.h>
#include <syslog.h>
#include <unistd.h>

#include "linux.h"

static struct {
    int spi_fd;
    struct gpiod_line *cs, *rst, *busy, *dio1;
    struct gpiod_line *tx_en, *rx_en;
} hw;

static void *irq_worker(void *arg) {
    (void)arg;
    while (sx126x_get_state() == SX126X_IDLE) {
        usleep(1000);
    }

    const struct timespec timeout = { .tv_sec = 60 };
    for (;;) {
        struct gpiod_line_event event;
        int result = gpiod_line_event_wait(hw.dio1, &timeout);
        if (result == 0) {
            syslog(LOG_INFO, "IRQ: Timeout");
            sx126x_handle_timeout();
            continue;
        }
        if (result < 0 || gpiod_line_event_read(hw.dio1, &event) != 0) {
            continue;
        }
        if (event.event_type == GPIOD_LINE_EVENT_RISING_EDGE) {
            sx126x_handle_irq();
        }
    }
}

static bool request_gpio(struct gpiod_line **out, uint8_t port, uint8_t pin,
                         const char *name, int type, int initial) {
    const struct gpiod_line_request_config config = {
        .consumer = name,
        .request_type = type,
    };
    syslog(LOG_INFO, "%s GPIO %i:%i", name, port, pin);

    struct gpiod_chip *chip = gpiod_chip_open_by_number(port);
    if (!chip) {
        syslog(LOG_ERR, "Cannot open GPIO chip for %s %i:%i: %m", name, port, pin);
        return false;
    }
    struct gpiod_line *line = gpiod_chip_get_line(chip, pin);
    if (!line || gpiod_line_request(line, &config, initial) < 0) {
        syslog(LOG_ERR, "Cannot request %s GPIO %i:%i: %m", name, port, pin);
        gpiod_chip_close(chip);
        return false;
    }
    *out = line;
    return true;
}

bool sx126x_init_spi(const char *spidev, uint8_t cs_port, uint8_t cs_pin) {
    hw.spi_fd = open(spidev, O_RDWR);
    if (hw.spi_fd < 0) {
        syslog(LOG_ERR, "Cannot open SPI %s: %m", spidev);
        return false;
    }
    syslog(LOG_INFO, "SPI %s", spidev);
    if (!request_gpio(&hw.cs, cs_port, cs_pin, "sx126x_cs", GPIOD_LINE_REQUEST_DIRECTION_OUTPUT, 1)) {
        close(hw.spi_fd);
        return false;
    }
    return true;
}

bool sx126x_init_rst(uint8_t port, uint8_t pin) {
    return request_gpio(&hw.rst, port, pin, "sx126x_rst", GPIOD_LINE_REQUEST_DIRECTION_OUTPUT, 0);
}

bool sx126x_init_busy(uint8_t port, uint8_t pin) {
    return request_gpio(&hw.busy, port, pin, "sx126x_busy", GPIOD_LINE_REQUEST_DIRECTION_INPUT, 0);
}

bool sx126x_init_dio1(uint8_t port, uint8_t pin) {
    if (!request_gpio(&hw.dio1, port, pin, "sx126x_dio1", GPIOD_LINE_REQUEST_EVENT_BOTH_EDGES, 0)) {
        return false;
    }
    pthread_t thread;
    int error = pthread_create(&thread, NULL, irq_worker, NULL);
    if (error) {
        syslog(LOG_ERR, "Cannot start DIO1 worker: %s", strerror(error));
        gpiod_chip_close(gpiod_line_get_chip(hw.dio1));
        hw.dio1 = NULL;
        return false;
    }
    pthread_detach(thread);
    return true;
}

bool sx126x_init_tx_en(uint8_t port, uint8_t pin) {
    return request_gpio(&hw.tx_en, port, pin, "sx126x_tx_en", GPIOD_LINE_REQUEST_DIRECTION_OUTPUT, 0);
}

bool sx126x_init_rx_en(uint8_t port, uint8_t pin) {
    return request_gpio(&hw.rx_en, port, pin, "sx126x_rx_en", GPIOD_LINE_REQUEST_DIRECTION_OUTPUT, 0);
}

void sx126x_hw_reset(void) {
    gpiod_line_set_value(hw.rst, 0);
    usleep(10000);
    gpiod_line_set_value(hw.rst, 1);
    usleep(10000);
}

void sx126x_wait_on_busy(void) {
    unsigned count = 0;
    while (gpiod_line_get_value(hw.busy) == 1) {
        usleep(1000);
        if (++count > 100) {
            syslog(LOG_INFO, "Busy: Timeout");
            sx126x_handle_timeout();
            return;
        }
    }
}

static void set_enable(struct gpiod_line *line, int value) {
    if (line) {
        gpiod_line_set_value(line, value);
    }
}

void sx126x_switch_ant(state_t state) {
    if (state == SX126X_IDLE) {
        set_enable(hw.rx_en, 0);
        set_enable(hw.tx_en, 0);
        return;
    }
    bool tx = state == SX126X_TX;
    set_enable(tx ? hw.rx_en : hw.tx_en, 0);
    usleep(100);
    set_enable(tx ? hw.tx_en : hw.rx_en, 1);
}

static bool spi_transfer(struct spi_ioc_transfer *parts, size_t count) {
    static pthread_mutex_t spi_lock = PTHREAD_MUTEX_INITIALIZER;
    size_t len = 0;
    for (size_t i = 0; i < count; ++i) {
        parts[i].speed_hz = 1000000;
        parts[i].bits_per_word = 8;
        len += parts[i].len;
    }

    /* Keep manual chip select and the whole transfer together across threads. */
    pthread_mutex_lock(&spi_lock);
    gpiod_line_set_value(hw.cs, 0);
    int result = ioctl(hw.spi_fd, SPI_IOC_MESSAGE(count), parts);
    gpiod_line_set_value(hw.cs, 1);
    pthread_mutex_unlock(&spi_lock);
    return result >= 0 && (size_t)result == len;
}

bool sx126x_spi_write(const uint8_t *tx, size_t len) {
    return sx126x_spi_exchange(tx, NULL, len);
}

bool sx126x_spi_exchange(const uint8_t *tx, uint8_t *rx, size_t len) {
    struct spi_ioc_transfer part = {
        .tx_buf = (uintptr_t)tx, .rx_buf = (uintptr_t)rx, .len = len,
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
