/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t band;
    uint8_t min;
    uint8_t max;
} csma_cw_t;

typedef struct {
    float   airtime;
    float   longterm_airtime;
    float   total_channel_util;
    float   longterm_channel_util;
    int8_t  current_rssi_dbm;
    int8_t  noise_floor_dbm;
    bool    possible_interference;
} csma_channel_t;

/* One owner supplies monotonic timestamps and the combined TX/RX busy state. */
void csma_set_busy(bool busy, uint64_t now_ms);
void csma_sample_rssi(int8_t rssi_dbm);
void csma_record_airtime(uint32_t airtime_ms, uint64_t now_ms);
csma_channel_t csma_channel(uint64_t now_ms);
csma_cw_t csma_window(uint64_t now_ms);
uint32_t csma_backoff_ms(uint64_t now_ms);
