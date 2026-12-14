/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <syslog.h>

#include "tcp.h"
#include "kiss.h"

static int server_fd;
static int client_fd = -1;
static pthread_mutex_t send_lock = PTHREAD_MUTEX_INITIALIZER;

void tcp_init(uint32_t port) {
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket failed");
        exit(EXIT_FAILURE);
    }

    int on = 1;

    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = INADDR_ANY,
        .sin_port = htons(port),
    };

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        syslog(LOG_ERR, "TCP bind failed");
        exit(EXIT_FAILURE);
    }

    if (listen(server_fd, 1) < 0) {
        syslog(LOG_ERR, "TCP listen");
        exit(EXIT_FAILURE);
    }

    syslog(LOG_INFO, "TCP listening on port %u", port);
}

void tcp_read(void) {
    uint8_t buf_in[KISS_MTU];
    kiss_decoder_t decoder = {0};
    int fd;

    do {
        fd = accept(server_fd, NULL, NULL);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        syslog(LOG_ERR, "TCP accept");
        exit(EXIT_FAILURE);
    }

    pthread_mutex_lock(&send_lock);
    client_fd = fd;
    pthread_mutex_unlock(&send_lock);
    syslog(LOG_INFO, "Client connected");

    while (true) {
        ssize_t res = read(fd, buf_in, sizeof(buf_in));
        if (res < 0 && errno == EINTR) {
            continue;
        }
        if (res <= 0) {
            break;
        }

        kiss_decode(&decoder, buf_in, res);
    }

    /* Wake a blocked sender before waiting for the lock. */
    shutdown(fd, SHUT_RDWR);
    pthread_mutex_lock(&send_lock);
    client_fd = -1;
    close(fd);
    pthread_mutex_unlock(&send_lock);
    syslog(LOG_INFO, "Client disconnected");
}

void tcp_send(const uint8_t *buf, size_t len) {
    pthread_mutex_lock(&send_lock);
    while (client_fd >= 0 && len > 0) {
        ssize_t sent = send(client_fd, buf, len, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent <= 0) {
            shutdown(client_fd, SHUT_RDWR);
            break;
        }
        buf += sent;
        len -= sent;
    }
    pthread_mutex_unlock(&send_lock);
}
