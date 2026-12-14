/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#include <stdlib.h>
#include "csma.h"

#define SLOTS_PER_BAND          15
#define SLOT_MS                 24
#define BAND_1_MAX_PCT          7
#define BAND_RANGE_PCT          (85 - BAND_1_MAX_PCT)
#define BAND_COUNT              4

#define BIN_MS                  7500
#define SHORT_WINDOW_MS         (2 * BIN_MS)
#define HOUR_MS                 (60 * 60 * 1000)
#define BIN_COUNT               (HOUR_MS / BIN_MS)
#define NOISE_SAMPLE_WEIGHT     (1.0f / 8.0f)
#define IDLE_RISE_DB            6
#define IDLE_RISE_SAMPLES       2

typedef struct {
    uint64_t airtime_ms;
    uint32_t busy_ms;
} usage_t;

static usage_t bins[BIN_COUNT];
static uint64_t last_ms;
static bool channel_busy;
static int8_t current_rssi_dbm;
static float noise_floor_dbm;
static bool have_rssi;
static unsigned elevated_samples;

static size_t advance_to(uint64_t now_ms) {
    /* At most one revolution is needed, even after a long pause. */
    if (now_ms > HOUR_MS && last_ms < now_ms - HOUR_MS) {
        last_ms = now_ms - HOUR_MS;
    }

    size_t index = (last_ms / BIN_MS) % BIN_COUNT;
    while (last_ms < now_ms) {
        uint32_t remaining_ms = BIN_MS - last_ms % BIN_MS;
        uint32_t elapsed_ms = now_ms - last_ms;
        uint32_t step_ms = elapsed_ms < remaining_ms ? elapsed_ms : remaining_ms;

        if (channel_busy) {
            bins[index].busy_ms += step_ms;
        }
        last_ms += step_ms;
        if (step_ms == remaining_ms) {
            index = (index + 1) % BIN_COUNT;
            bins[index] = (usage_t){0};
        }
    }
    return index;
}

static usage_t recent_usage(uint64_t now_ms) {
    size_t current = advance_to(now_ms);
    size_t previous = (current + BIN_COUNT - 1) % BIN_COUNT;
    return (usage_t) {
        .airtime_ms = bins[current].airtime_ms + bins[previous].airtime_ms,
        .busy_ms = bins[current].busy_ms + bins[previous].busy_ms
    };
}

static float fraction(uint64_t duration_ms, uint32_t window_ms) {
    return duration_ms >= window_ms ? 1.0f : (float)duration_ms / window_ms;
}

void csma_set_busy(bool busy, uint64_t now_ms) {
    advance_to(now_ms);
    channel_busy = busy;
}

void csma_sample_rssi(int8_t rssi_dbm) {
    if (channel_busy) {
        return;
    }
    current_rssi_dbm = rssi_dbm;
    if (have_rssi) {
        /* Sustained excess over the idle baseline is only an interference estimate. */
        if (rssi_dbm - noise_floor_dbm < IDLE_RISE_DB) {
            elevated_samples = 0;
        } else if (elevated_samples < IDLE_RISE_SAMPLES) {
            elevated_samples++;
        }
        noise_floor_dbm += NOISE_SAMPLE_WEIGHT * (rssi_dbm - noise_floor_dbm);
    } else {
        noise_floor_dbm = rssi_dbm;
        have_rssi = true;
    }
}

void csma_record_airtime(uint32_t airtime_ms, uint64_t now_ms) {
    /* Charge estimated TX airtime at start. Busy time follows actual events. */
    size_t current = advance_to(now_ms);
    bins[current].airtime_ms += airtime_ms;
}

csma_channel_t csma_channel(uint64_t now_ms) {
    usage_t recent = recent_usage(now_ms);
    usage_t hour = {0};
    for (size_t i = 0; i < BIN_COUNT; i++) {
        hour.airtime_ms += bins[i].airtime_ms;
        hour.busy_ms += bins[i].busy_ms;
    }

    return (csma_channel_t) {
        .airtime = fraction(recent.airtime_ms, SHORT_WINDOW_MS),
        .longterm_airtime = fraction(hour.airtime_ms, HOUR_MS),
        .total_channel_util = fraction(recent.busy_ms, SHORT_WINDOW_MS),
        .longterm_channel_util = fraction(hour.busy_ms, HOUR_MS),
        .current_rssi_dbm = current_rssi_dbm,
        .noise_floor_dbm = (int8_t)(noise_floor_dbm + (noise_floor_dbm < 0 ? -0.5f : 0.5f)),
        .possible_interference = elevated_samples == IDLE_RISE_SAMPLES
    };
}

csma_cw_t csma_window(uint64_t now_ms) {
    usage_t recent = recent_usage(now_ms);
    int airtime_pct = fraction(recent.airtime_ms, SHORT_WINDOW_MS) * 100;
    int band = 1;
    if (airtime_pct > BAND_1_MAX_PCT) {
        band = 2 + airtime_pct * (BAND_COUNT - 2) / BAND_RANGE_PCT;
        if (band > BAND_COUNT) {
            band = BAND_COUNT;
        }
    }
    return (csma_cw_t) {
        .band = band,
        .min = (band - 1) * SLOTS_PER_BAND,
        .max = band * SLOTS_PER_BAND - 1
    };
}

uint32_t csma_backoff_ms(uint64_t now_ms) {
    csma_cw_t cw = csma_window(now_ms);
    return (cw.min + random() % SLOTS_PER_BAND) * SLOT_MS;
}
