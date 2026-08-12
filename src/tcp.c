/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <syslog.h>

#include "util.h"
#include "kiss.h"
#include "rnode.h"

static struct sockaddr_in   address;
static int                  server_fd;
static int                  client_fd = -1;
static uint8_t              buf_in[MTU] = {0};

void tcp_init(uint32_t port) {
    syslog(LOG_DEBUG, "TCP: creating server socket for port %u", (unsigned int) port);

    if ((server_fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        syslog(LOG_ERR, "TCP: socket creation failed: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }

    int on = 1;

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
        syslog(LOG_WARNING, "TCP: unable to enable SO_REUSEADDR: %s", strerror(errno));
    }

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(port);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        syslog(LOG_ERR, "TCP: bind on port %u failed: %s", (unsigned int) port, strerror(errno));
        exit(EXIT_FAILURE);
    }

    if (listen(server_fd, 1) < 0) {
        syslog(LOG_ERR, "TCP: listen failed: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }

    syslog(LOG_INFO, "TCP listening on port %u", (unsigned int) port);
}

void tcp_read() {
    socklen_t addrlen = sizeof(address);
    char peer_address[INET_ADDRSTRLEN] = "unknown";

    syslog(LOG_DEBUG, "TCP: waiting for a client connection");

    if ((client_fd = accept(server_fd, (struct sockaddr *)&address, &addrlen)) < 0) {
        syslog(LOG_ERR, "TCP: accept failed: %s", strerror(errno));
        exit(EXIT_FAILURE);
    }

    if (inet_ntop(AF_INET, &address.sin_addr, peer_address, sizeof(peer_address)) == NULL) {
        syslog(LOG_DEBUG, "TCP: unable to format client address: %s", strerror(errno));
    }

    syslog(LOG_INFO, "TCP client connected from %s:%u", peer_address,
           (unsigned int) ntohs(address.sin_port));

    while (true) {
        ssize_t res = read(client_fd, buf_in, sizeof(buf_in));

        if (res == 0) {
            syslog(LOG_INFO, "TCP client %s:%u disconnected", peer_address,
                   (unsigned int) ntohs(address.sin_port));
            close(client_fd);
            client_fd = -1;
            break;
        }

        if (res < 0) {
            syslog(LOG_WARNING, "TCP: read from %s:%u failed: %s", peer_address,
                   (unsigned int) ntohs(address.sin_port), strerror(errno));
            close(client_fd);
            client_fd = -1;
            break;
        }

        syslog(LOG_DEBUG, "TCP: received %zd bytes from %s:%u", res, peer_address,
               (unsigned int) ntohs(address.sin_port));

        kiss_decode(buf_in, (size_t) res);
    }
}

void tcp_send(const uint8_t *buf, size_t len) {
    if (client_fd >= 0) {
        ssize_t sent = send(client_fd, buf, len, 0);

        if (sent < 0) {
            syslog(LOG_WARNING, "TCP: send of %zu bytes failed: %s", len, strerror(errno));
        } else if ((size_t) sent != len) {
            syslog(LOG_WARNING, "TCP: short send: wrote %zd of %zu bytes", sent, len);
        } else {
            syslog(LOG_DEBUG, "TCP: sent %zu bytes", len);
        }
    } else {
        syslog(LOG_DEBUG, "TCP: dropping %zu-byte response because no client is connected", len);
    }
}
