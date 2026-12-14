/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <syslog.h>
#include <unistd.h>

#include "tcp.h"

#define TCP_READ_SIZE    1024
#define TCP_OUTPUT_SIZE  (16 * 1024)
#define SOCKET_FLAGS     (SOCK_NONBLOCK | SOCK_CLOEXEC)

static int server_fd = -1;
static struct {
    int fd;
    bool eof;
    uint8_t output[TCP_OUTPUT_SIZE];
    size_t pending;
} client = { .fd = -1 };

bool tcp_init(uint32_t port) {
    if (port > UINT16_MAX) {
        syslog(LOG_ERR, "Invalid TCP port %u", port);
        return false;
    }

    server_fd = socket(AF_INET, SOCK_STREAM | SOCKET_FLAGS, 0);
    if (server_fd < 0) {
        syslog(LOG_ERR, "TCP socket: %m");
        return false;
    }

    int on = 1;
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = INADDR_ANY,
        .sin_port = htons(port),
    };
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0 ||
        bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(server_fd, 1) < 0) {
        syslog(LOG_ERR, "Cannot listen on TCP port %u: %m", port);
        close(server_fd);
        return false;
    }

    syslog(LOG_INFO, "TCP listening on port %u", port);
    return true;
}

struct pollfd tcp_pollfd(void) {
    if (client.fd < 0) {
        return (struct pollfd){ .fd = server_fd, .events = POLLIN };
    }
    short events = client.eof ? 0 : POLLIN;
    if (client.pending) {
        events |= POLLOUT;
    }
    return (struct pollfd){ .fd = client.fd, .events = events };
}

static bool transient_error(void) {
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

static void disconnect(void) {
    close(client.fd);
    client.fd = -1;
    client.eof = false;
    client.pending = 0;
    syslog(LOG_INFO, "Client disconnected");
}

void tcp_send(const uint8_t *buf, size_t len) {
    if (client.fd < 0 || client.eof) {
        return;
    }
    if (len > sizeof(client.output) - client.pending) {
        syslog(LOG_WARNING, "TCP output buffer full, dropping slow client");
        disconnect();
        return;
    }
    memcpy(client.output + client.pending, buf, len);
    client.pending += len;
}

/* One write and one read per wakeup leave time for radio events. */
bool tcp_process(struct pollfd ready, tcp_receive_t receive, void (*connected)(void)) {
    /* A radio event can disconnect a slow client after poll returns. */
    if (ready.fd != tcp_pollfd().fd) return true;

    short revents = ready.revents;
    if (client.fd < 0) {
        if (revents & (POLLERR | POLLHUP | POLLNVAL)) {
            syslog(LOG_ERR, "TCP listener unavailable");
            return false;
        }
        client.fd = accept4(server_fd, NULL, NULL, SOCKET_FLAGS);
        if (client.fd < 0) {
            if (transient_error() || errno == ECONNABORTED) return true;
            syslog(LOG_ERR, "TCP accept: %m");
            return false;
        }
        connected();
        syslog(LOG_INFO, "Client connected");
        return true;
    }

    if (revents & (POLLERR | POLLNVAL)) {
        disconnect();
        return true;
    }

    if ((revents & POLLOUT) && client.pending) {
        ssize_t sent = send(client.fd, client.output, client.pending, MSG_NOSIGNAL);
        if (sent > 0) {
            client.pending -= sent;
            memmove(client.output, client.output + sent, client.pending);
        } else if (sent == 0 || !transient_error()) {
            disconnect();
            return true;
        }
    }

    if ((revents & POLLIN) && !client.eof) {
        uint8_t buf[TCP_READ_SIZE];
        ssize_t len = recv(client.fd, buf, sizeof(buf), 0);
        if (len > 0) {
            receive(buf, len);
            return true;
        }
        if (len < 0 && !transient_error()) {
            disconnect();
            return true;
        }
        client.eof = len == 0;
    }

    if ((revents & POLLHUP) || (client.eof && !client.pending)) {
        disconnect();
    }
    return true;
}
