#ifndef OBSERVATORY_TYPES_H
#define OBSERVATORY_TYPES_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_wifi.h"

#define OBSERVATORY_VERSION "v0.2.0"
#define OBSERVATORY_MAX_APS 64
#define OBSERVATORY_RSSI_HISTORY_SIZE 60
#define OBSERVATORY_SCAN_INTERVAL_MS 10000
#define OBSERVATORY_MAX_2G_CHANNEL 13
#define OBSERVATORY_RSSI_CHANGE_DB 12

typedef struct {
    uint8_t bssid[6];
    char ssid[33];

    int8_t rssi;
    uint8_t primary_channel;

    wifi_second_chan_t secondary_channel;
    wifi_auth_mode_t auth_mode;

    bool supports_11b;
    bool supports_11g;
    bool supports_11n;
    bool supports_11ax;
    bool supports_wps;

    uint32_t first_seen_ms;
    uint32_t last_seen_ms;
    uint32_t seen_count;
} observed_ap_t;

typedef struct {
    int8_t samples[OBSERVATORY_RSSI_HISTORY_SIZE];
    uint8_t write_index;
    uint8_t sample_count;
} rssi_history_t;

typedef struct {
    observed_ap_t ap;
    rssi_history_t rssi_history;
    bool seen_in_previous_scan;
    bool seen_in_current_scan;
    uint32_t missed_count;
} tracked_ap_t;

typedef struct {
    tracked_ap_t aps[OBSERVATORY_MAX_APS];
    uint16_t ap_count;
    uint32_t scan_count;
} observatory_state_t;

#endif
