#ifndef NETWORK_ANALYZER_H
#define NETWORK_ANALYZER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_wifi.h"

#define OBSERVATORY_FIRMWARE_VERSION "0.3.0"
#define OBSERVATORY_MAX_APS 64
#define OBSERVATORY_RSSI_HISTORY_SIZE 60
#define OBSERVATORY_MAX_2G_CHANNEL 13
#define OBSERVATORY_RECOMMENDATION_MAX_CHANNEL 11
#define OBSERVATORY_CHANNEL_COUNT OBSERVATORY_MAX_2G_CHANNEL
#define OBSERVATORY_MAX_EVENTS 40
#define OBSERVATORY_RSSI_CHANGE_DB 12
#define OBSERVATORY_DISAPPEARED_AFTER_MISSED 3
#define OBSERVATORY_DISAPPEARED_AFTER_MS 90000U
#define OBSERVATORY_EVICT_AFTER_MS 900000U
#define OBSERVATORY_DEVICE_NAME_LEN 32
#define OBSERVATORY_EVENT_MESSAGE_LEN 128
#define OBSERVATORY_EVENT_SEVERITY_LEN 12
#define OBSERVATORY_EVENT_TYPE_LEN 28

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
    uint32_t timestamp_ms;
    int8_t rssi;
} rssi_sample_t;

typedef struct {
    rssi_sample_t samples[OBSERVATORY_RSSI_HISTORY_SIZE];
    uint8_t write_index;
    uint8_t sample_count;
} rssi_history_t;

typedef struct {
    observed_ap_t ap;
    rssi_history_t rssi_history;
    bool seen_in_previous_scan;
    bool seen_in_current_scan;
    bool disappearance_reported;
    bool pinned;
    uint32_t missed_count;
    uint16_t ssid_peer_count;
} tracked_ap_t;

typedef struct {
    uint8_t channel;
    uint8_t ap_count;
    int8_t strongest_rssi;
    uint8_t wide_channel_count;
    uint8_t observed_interference;
    uint8_t stability;
    uint16_t score;
    char rating[8];
} channel_analysis_t;

typedef struct {
    uint32_t id;
    uint32_t timestamp_ms;
    char type[OBSERVATORY_EVENT_TYPE_LEN];
    char severity[OBSERVATORY_EVENT_SEVERITY_LEN];
    char bssid[18];
    char ssid[33];
    char message[OBSERVATORY_EVENT_MESSAGE_LEN];
} observatory_event_t;

void network_analyzer_observed_from_record(const wifi_ap_record_t *record,
                                           uint32_t now_ms,
                                           observed_ap_t *out);
bool network_analyzer_bssid_equal(const uint8_t left[6], const uint8_t right[6]);
bool network_analyzer_parse_bssid(const char *text, uint8_t out[6]);
void network_analyzer_bssid_to_string(const uint8_t bssid[6], char *buffer, size_t buffer_size);

const char *network_analyzer_auth_mode_name(wifi_auth_mode_t auth_mode);
const char *network_analyzer_secondary_channel_api_name(wifi_second_chan_t second);
const char *network_analyzer_secondary_channel_label(wifi_second_chan_t second);
const char *network_analyzer_display_ssid(const observed_ap_t *ap);
void network_analyzer_phy_modes_string(const observed_ap_t *ap, char *buffer, size_t buffer_size);

void rssi_history_init(rssi_history_t *history);
void rssi_history_add(rssi_history_t *history, uint32_t timestamp_ms, int8_t rssi);
bool rssi_history_average(const rssi_history_t *history, int8_t *average);
bool rssi_history_min_max(const rssi_history_t *history, int8_t *min_rssi, int8_t *max_rssi);
uint8_t rssi_history_stability_percent(const rssi_history_t *history);

void network_analyzer_analyze_channels(const tracked_ap_t *tracked_aps,
                                       uint16_t tracked_count,
                                       channel_analysis_t channels[OBSERVATORY_CHANNEL_COUNT],
                                       uint8_t *recommended_channel);

#endif
