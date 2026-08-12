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
#include <stdio.h>
#include <string.h>
#include <syslog.h>

#include "queue.h"
#include "util.h"
#include "rnode.h"
#include "csma.h"

typedef struct item_t {
    uint8_t         *data;
    size_t          len;
    struct item_t   *next;
} item_t;

static struct item_t    *head = NULL;
static struct item_t    *tail = NULL;
static pthread_mutex_t  mux;
static size_t           queued_items = 0;
static size_t           queued_bytes = 0;

static bool             tx_enable = false;
static uint64_t         tx_delay;
static uint32_t         tx_header_timeout;
static uint32_t         tx_data_timeout;
static uint64_t         tx_disabled;
static uint64_t         tx_wait_timeout;
static uint64_t         rssi_delay;

static const char *medium_cause_name(cause_medium_t cause) {
    switch (cause) {
        case CAUSE_INIT:                 return "init";
        case CAUSE_PREAMBLE_DETECTED:    return "preamble-detected";
        case CAUSE_HEADER_VALID:         return "header-valid";
        case CAUSE_HEADER_ERR:           return "header-error";
        case CAUSE_RX_DONE:              return "rx-done";
        case CAUSE_TX_DONE:              return "tx-done";
    }

    return "unknown";
}

static bool send_packet() {
    bool res = false;
    size_t remaining_items = 0;
    size_t remaining_bytes = 0;

    if (head != NULL) {
        pthread_mutex_lock(&mux);

        item_t *item = head;

        pthread_mutex_unlock(&mux);

        syslog(LOG_INFO, "Queue: pop to air (%zu bytes)", item->len);
        uint32_t airtime = rnode_to_air(item->data, item->len);
        tx_wait_timeout = get_time() + airtime * 2;
        syslog(LOG_DEBUG,
               "Queue: TX started; estimated airtime=%u ms, timeout_at=%llu ms",
               (unsigned int) airtime, (unsigned long long) tx_wait_timeout);

        pthread_mutex_lock(&mux);

        if (head == tail) {
            head = tail  = NULL;
        } else {
            head = head->next;
        }

        queued_items--;
        queued_bytes -= item->len;
        remaining_items = queued_items;
        remaining_bytes = queued_bytes;
        free(item->data);
        free(item);

        res = true;

        pthread_mutex_unlock(&mux);
        syslog(LOG_DEBUG, "Queue: packet removed; depth=%zu, queued_bytes=%zu",
               remaining_items, remaining_bytes);
        csma_update_airtime();
    }

    return res;
}

static void * queue_worker(void *p) {
    (void) p;
    pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL);
    pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
    syslog(LOG_DEBUG, "Queue: worker started");

    while (true) {
        uint64_t now = get_time();

        if (sx126x_get_state() != SX126X_TX) {
            if (tx_enable) {
                if (now >= tx_delay) {
                    uint32_t delay = csma_get_cw();

                    if (send_packet()) {
                        syslog(LOG_DEBUG, "Queue: next TX opportunity in %u ms",
                               (unsigned int) delay);
                    }
                    tx_delay = now + delay;
                } else if (now > rssi_delay) {
                    rssi_delay = now + 1000;

                    csma_update_current_rssi();
                }
            } else {
                if (now >= tx_disabled) {
                    syslog(LOG_WARNING,
                           "Queue: TX was disabled past medium timeout; forcing it enabled");
                    tx_enable = true;
                }
            }
        } else if (now > tx_wait_timeout) {
            syslog(LOG_WARNING,
                   "Queue: TX completion timeout at %llu ms (deadline %llu ms); restarting radio",
                   (unsigned long long) now, (unsigned long long) tx_wait_timeout);
            rnode_start();
        }
        usleep(1000);
    }
}

void queue_init() {

    pthread_mutex_init(&mux, NULL);

    pthread_t thread;

    int err = pthread_create(&thread, NULL, queue_worker, NULL);

    if (err != 0) {
        syslog(LOG_ERR, "Queue: unable to create worker thread: %s", strerror(err));
        return;
    }

    pthread_detach(thread);
    syslog(LOG_DEBUG, "Queue: initialized");
}

void queue_set_busy_timeout(uint32_t header_ms, uint32_t data_ms) {
    tx_header_timeout = header_ms;
    tx_data_timeout = data_ms;
    syslog(LOG_DEBUG, "Queue: medium timeouts set to header=%u ms, data=%u ms",
           (unsigned int) header_ms, (unsigned int) data_ms);
}

void queue_push(const uint8_t *buf, size_t len) {
    syslog(LOG_INFO, "Queue: push (%zu bytes)", len);

    item_t *item = malloc(sizeof(item_t));

    if (item == NULL) {
        syslog(LOG_ERR, "Queue: unable to allocate item for %zu-byte packet", len);
        return;
    }

    item->data = malloc(len);

    if (item->data == NULL) {
        syslog(LOG_ERR, "Queue: unable to allocate %zu-byte packet buffer", len);
        free(item);
        return;
    }

    item->len = len;
    item->next = NULL;

    memcpy(item->data, buf, len);

    pthread_mutex_lock(&mux);

    if (head == NULL && tail == NULL) {
        head = tail = item;
    } else {
        tail->next = item;
        tail = item;
    }

    queued_items++;
    queued_bytes += len;
    syslog(LOG_DEBUG, "Queue: packet added; depth=%zu, queued_bytes=%zu",
           queued_items, queued_bytes);

    pthread_mutex_unlock(&mux);
}

void queue_medium_state(cause_medium_t cause) {
    uint64_t    now = get_time();

    syslog(LOG_DEBUG, "Queue: medium event=%s at %llu ms",
           medium_cause_name(cause), (unsigned long long) now);

    switch(cause) {
        case CAUSE_INIT:
        case CAUSE_TX_DONE:
        case CAUSE_RX_DONE:
        case CAUSE_HEADER_ERR:
            tx_enable = true;
            tx_delay = now + csma_get_cw();
            syslog(LOG_DEBUG, "Queue: TX enabled; next opportunity at %llu ms",
                   (unsigned long long) tx_delay);
            break;

        case CAUSE_PREAMBLE_DETECTED:
            tx_enable = false;
            tx_disabled = now + tx_header_timeout;
            syslog(LOG_DEBUG, "Queue: TX disabled for preamble; timeout_at=%llu ms",
                   (unsigned long long) tx_disabled);
            break;

        case CAUSE_HEADER_VALID:
            tx_enable = false;
            tx_disabled = now + tx_data_timeout;
            syslog(LOG_DEBUG, "Queue: TX disabled for packet reception; timeout_at=%llu ms",
                   (unsigned long long) tx_disabled);
            break;
    }
}
