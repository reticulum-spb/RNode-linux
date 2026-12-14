/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdlib.h>
#include "csma.h"
#include "sx126x.h"
#include "util.h"
#include "rnode.h"

#define CSMA_CW_PER_BAND_WINDOWS    15
#define CSMA_SLOT_MS                24
#define CSMA_BAND_1_MAX_AIRTIME     7
#define CSMA_BAND_N_MIN_AIRTIME     85
#define CSMA_CW_BANDS               4

#define AIRTIME_LONGTERM            3600
#define AIRTIME_LONGTERM_MS         (AIRTIME_LONGTERM * 1000)

#define STATUS_INTERVAL_MS          3
#define DCD_SAMPLES                 2500
#define AIRTIME_BINLEN_MS           (STATUS_INTERVAL_MS * DCD_SAMPLES)
#define AIRTIME_BINS                (AIRTIME_LONGTERM_MS / AIRTIME_BINLEN_MS)

static csma_channel_t   channel;
static _Atomic uint8_t  cw_band = 1;
static uint16_t         airtime_bins[AIRTIME_BINS];

static long map(long x, long in_min, long in_max, long out_min, long out_max) {
    const long run = in_max - in_min;
    const long rise = out_max - out_min;
    const long delta = x - in_min;

    return (delta * rise) / run + out_min;
}

static csma_cw_t current_window(void) {
    uint8_t band = cw_band;
    return (csma_cw_t) {
        .band = band,
        .min = (band - 1) * CSMA_CW_PER_BAND_WINDOWS,
        .max = band * CSMA_CW_PER_BAND_WINDOWS - 1
    };
}

static void update_csma_parameters(void) {
    int32_t airtime_pct = channel.airtime * 100;
    int32_t new_cw_band;

    if (airtime_pct <= CSMA_BAND_1_MAX_AIRTIME) {
        new_cw_band = 1;
    } else {
        int32_t at = airtime_pct + CSMA_BAND_1_MAX_AIRTIME;

        new_cw_band = map(at, CSMA_BAND_1_MAX_AIRTIME, CSMA_BAND_N_MIN_AIRTIME, 2, CSMA_CW_BANDS);
    }

    if (new_cw_band > CSMA_CW_BANDS) {
        new_cw_band = CSMA_CW_BANDS;
    }

    if (new_cw_band != cw_band) {
        cw_band = (uint8_t)new_cw_band;
        csma_cw_t cw = current_window();
        rnode_send_stat_csma(&cw);
    }
}

void csma_record_airtime(uint32_t airtime_ms) {
    uint16_t current = (monotonic_ms() % AIRTIME_LONGTERM_MS) / AIRTIME_BINLEN_MS;
    uint16_t previous = (current + AIRTIME_BINS - 1) % AIRTIME_BINS;

    airtime_bins[current] += airtime_ms;
    airtime_bins[(current + 1) % AIRTIME_BINS] = 0;
    channel.airtime = (airtime_bins[current] + airtime_bins[previous]) / (2.0f * AIRTIME_BINLEN_MS);

    uint32_t longterm_airtime_sum = 0;
    for (uint16_t bin = 0; bin < AIRTIME_BINS; bin++) {
        longterm_airtime_sum += airtime_bins[bin];
    }
    channel.longterm_airtime = (float)longterm_airtime_sum / AIRTIME_LONGTERM_MS;

    update_csma_parameters();
    rnode_send_stat_channel(&channel);
}

uint32_t csma_backoff_ms(void) {
    csma_cw_t cw = current_window();
    return (cw.min + random() % (cw.max - cw.min + 1)) * CSMA_SLOT_MS;
}

void csma_update_current_rssi(void) {
    channel.current_rssi = sx126x_current_rssi();
}
