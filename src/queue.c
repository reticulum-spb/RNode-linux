/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <syslog.h>

#include "queue.h"
#include "util.h"
#include "rnode.h"
#include "csma.h"

typedef struct item_t {
    struct item_t   *next;
    size_t          len;
    uint8_t         data[];
} item_t;

static item_t *head;
static item_t *tail;
static pthread_mutex_t mux = PTHREAD_MUTEX_INITIALIZER;

static struct {
    bool tx_enabled;
    uint32_t header_timeout_ms;
    uint32_t data_timeout_ms;
    uint64_t busy_until_ms;
    uint64_t next_tx_ms;
    uint64_t tx_deadline_ms;
    uint64_t next_rssi_ms;
} schedule;

static item_t *pop_locked(void) {
    item_t *item = head;

    if (item) {
        head = item->next;
        if (!head) {
            tail = NULL;
        }
    }

    return item;
}

static void send_packet(item_t *item) {
    syslog(LOG_INFO, "Queue: pop to air (%zu)", item->len);
    uint32_t airtime_ms = rnode_to_air(item->data, item->len);
    schedule.tx_deadline_ms = monotonic_ms() + 2 * airtime_ms;
    free(item);
    csma_record_airtime(airtime_ms);
}

static void queue_tick(uint64_t now) {
    if (sx126x_get_state() == SX126X_TX) {
        if (now > schedule.tx_deadline_ms) {
            syslog(LOG_WARNING, "TX wait timeout! Radio restart");
            rnode_start();
        }
        return;
    }

    item_t *item = NULL;
    bool update_rssi = false;

    pthread_mutex_lock(&mux);
    if (!schedule.tx_enabled) {
        if (now >= schedule.busy_until_ms) {
            syslog(LOG_WARNING, "TX disabled too long!");
            schedule.tx_enabled = true;
        }
    } else if (now >= schedule.next_tx_ms) {
        schedule.next_tx_ms = now + csma_backoff_ms();
        item = pop_locked();
    } else if (now > schedule.next_rssi_ms) {
        schedule.next_rssi_ms = now + 1000;
        update_rssi = true;
    }
    pthread_mutex_unlock(&mux);

    if (item) {
        send_packet(item);
    } else if (update_rssi) {
        csma_update_current_rssi();
    }
}

static void *queue_worker(void *arg) {
    (void)arg;
    while (true) {
        queue_tick(monotonic_ms());
        usleep(1000);
    }
}

bool queue_init(void) {
    queue_medium_state(CAUSE_INIT);
    pthread_t thread;
    int error = pthread_create(&thread, NULL, queue_worker, NULL);
    if (error) {
        syslog(LOG_ERR, "Cannot start queue worker: %s", strerror(error));
        return false;
    }
    pthread_detach(thread);
    return true;
}

void queue_set_busy_timeout(uint32_t header_ms, uint32_t data_ms) {
    pthread_mutex_lock(&mux);
    schedule.header_timeout_ms = header_ms;
    schedule.data_timeout_ms = data_ms;
    pthread_mutex_unlock(&mux);
}

void queue_push(const uint8_t *buf, size_t len) {
    syslog(LOG_INFO, "Queue: push (%zu bytes)", len);

    if (len > SIZE_MAX - sizeof(item_t)) {
        syslog(LOG_ERR, "Queue: item too large");
        return;
    }

    item_t *item = malloc(sizeof(*item) + len);
    if (!item) {
        syslog(LOG_ERR, "Queue: allocation failed");
        return;
    }
    item->len = len;
    item->next = NULL;
    memcpy(item->data, buf, len);

    pthread_mutex_lock(&mux);
    if (tail) {
        tail->next = item;
    } else {
        head = item;
    }
    tail = item;
    pthread_mutex_unlock(&mux);
}

void queue_medium_state(cause_medium_t cause) {
    uint64_t now = monotonic_ms();

    pthread_mutex_lock(&mux);
    switch (cause) {
        case CAUSE_INIT:
        case CAUSE_TX_DONE:
            schedule.tx_enabled = true;
            schedule.next_tx_ms = now;
            break;

        case CAUSE_RX_DONE:
        case CAUSE_HEADER_ERR:
            schedule.tx_enabled = true;
            schedule.next_tx_ms = now + csma_backoff_ms();
            break;

        case CAUSE_PREAMBLE_DETECTED:
            schedule.tx_enabled = false;
            schedule.busy_until_ms = now + schedule.header_timeout_ms;
            break;

        case CAUSE_HEADER_VALID:
            schedule.tx_enabled = false;
            schedule.busy_until_ms = now + schedule.data_timeout_ms;
            break;
    }
    pthread_mutex_unlock(&mux);
}
