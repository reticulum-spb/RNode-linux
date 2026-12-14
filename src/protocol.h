/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  RNode Linux
 *
 *  Copyright (c) 2025 Belousov Oleg aka R1CBU
 */

#pragma once

enum {
    CMD_DATA        = 0x00,
    CMD_FREQUENCY   = 0x01,
    CMD_BANDWIDTH   = 0x02,
    CMD_TXPOWER     = 0x03,
    CMD_SF          = 0x04,
    CMD_CR          = 0x05,
    CMD_RADIO_STATE = 0x06,
    CMD_DETECT      = 0x08,
    CMD_LEAVE       = 0x0A,
    CMD_STAT_RSSI   = 0x23,
    CMD_STAT_SNR    = 0x24,
    CMD_STAT_CHTM   = 0x25,
    CMD_STAT_CSMA   = 0x28,
    CMD_PLATFORM    = 0x48,
    CMD_MCU         = 0x49,
    CMD_FW_VERSION  = 0x50,
    CMD_ERROR       = 0x90,
};

enum {
    ERROR_INITRADIO     = 0x01,
    ERROR_TXFAILED      = 0x02,
    ERROR_QUEUE_FULL    = 0x04,
    ERROR_MODEM_TIMEOUT = 0x06,
};

#define DETECT_RESP         0x46
#define PLATFORM_ID         0x60
#define RADIO_STATE_OFF     0x00
#define RADIO_STATE_ON      0x01
#define RSSI_OFFSET         157
#define NO_INTERFERENCE     0xFF
#define CHANNEL_SCALE       10000
