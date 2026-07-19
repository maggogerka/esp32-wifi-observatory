#include "network_analyzer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t channel;
    uint8_t ap_count;
    int8_t strongest_rssi;
    uint8_t wide_channel_count;
    uint32_t interference_units;
    uint16_t stability_total;
    uint8_t stability_count;
} channel_accumulator_t;

static uint32_t pow10_u32(uint8_t exponent)
{
    uint32_t result = 1;
    for (uint8_t i = 0; i < exponent; i++) {
        result *= 10;
    }

    return result;
}

static uint32_t rssi_to_relative_energy_units(int8_t rssi)
{
    if (rssi > -30) {
        rssi = -30;
    }
    if (rssi < -100) {
        rssi = -100;
    }

    static const uint16_t tenth_db_factor_q8[10] = {
        256, 322, 406, 511, 643, 810, 1019, 1283, 1615, 2033,
    };

    uint8_t attenuation_db = (uint8_t)(-30 - rssi);
    uint8_t decade = attenuation_db / 10;
    uint8_t remainder = attenuation_db % 10;
    uint32_t denominator = pow10_u32(decade) * tenth_db_factor_q8[remainder];
    uint32_t numerator = 1000000U * 256U;
    uint32_t units = numerator / denominator;

    return units > 0 ? units : 1;
}

static uint8_t interference_percent(uint32_t interference_units)
{
    const uint32_t saturated_interference_units = 5000;
    uint32_t percent = (interference_units * 100U) / saturated_interference_units;

    return (uint8_t)(percent > 100U ? 100U : percent);
}

static const char *rating_for(uint8_t interference, uint8_t stability)
{
    if (interference >= 65 || stability < 45) {
        return "poor";
    }
    if (interference >= 35 || stability < 70) {
        return "fair";
    }

    return "good";
}

static uint8_t channel_stability_percent(const channel_accumulator_t *stats)
{
    if (stats->stability_count == 0) {
        return 100;
    }

    return (uint8_t)(stats->stability_total / stats->stability_count);
}

static bool is_wide_channel(const observed_ap_t *ap)
{
    return ap->secondary_channel != WIFI_SECOND_CHAN_NONE;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}

static void add_ap_to_channel_stats(channel_accumulator_t *stats, const tracked_ap_t *tracked)
{
    const observed_ap_t *ap = &tracked->ap;
    if (!tracked->seen_in_current_scan ||
        ap->primary_channel < 1 ||
        ap->primary_channel > OBSERVATORY_MAX_2G_CHANNEL) {
        return;
    }

    channel_accumulator_t *primary = &stats[ap->primary_channel - 1];
    primary->ap_count++;
    if (primary->strongest_rssi == -128 || ap->rssi > primary->strongest_rssi) {
        primary->strongest_rssi = ap->rssi;
    }
    if (is_wide_channel(ap)) {
        primary->wide_channel_count++;
    }
    primary->stability_total += rssi_history_stability_percent(&tracked->rssi_history);
    primary->stability_count++;

    static const uint8_t overlap_weight_percent[5] = {100, 80, 60, 35, 15};
    uint32_t energy = rssi_to_relative_energy_units(ap->rssi);

    for (uint8_t channel = 1; channel <= OBSERVATORY_MAX_2G_CHANNEL; channel++) {
        uint8_t distance = (uint8_t)abs((int)ap->primary_channel - (int)channel);
        if (distance >= 5) {
            continue;
        }

        stats[channel - 1].interference_units +=
            (energy * overlap_weight_percent[distance]) / 100U;
    }
}

void network_analyzer_observed_from_record(const wifi_ap_record_t *record,
                                           uint32_t now_ms,
                                           observed_ap_t *out)
{
    memset(out, 0, sizeof(*out));

    memcpy(out->bssid, record->bssid, sizeof(out->bssid));
    memcpy(out->ssid, record->ssid, sizeof(out->ssid) - 1);
    out->ssid[sizeof(out->ssid) - 1] = '\0';

    out->rssi = record->rssi;
    out->primary_channel = record->primary;
    out->secondary_channel = record->second;
    out->auth_mode = record->authmode;

    out->supports_11b = record->phy_11b;
    out->supports_11g = record->phy_11g;
    out->supports_11n = record->phy_11n;
    out->supports_11ax = record->phy_11ax;
    out->supports_wps = record->wps;

    out->first_seen_ms = now_ms;
    out->last_seen_ms = now_ms;
    out->seen_count = 1;
}

bool network_analyzer_bssid_equal(const uint8_t left[6], const uint8_t right[6])
{
    return memcmp(left, right, 6) == 0;
}

bool network_analyzer_parse_bssid(const char *text, uint8_t out[6])
{
    if (text == NULL || strlen(text) != 17) {
        return false;
    }

    for (uint8_t i = 0; i < 6; i++) {
        size_t offset = (size_t)i * 3U;
        int hi = hex_value(text[offset]);
        int lo = hex_value(text[offset + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        if (i < 5 && text[offset + 2] != ':') {
            return false;
        }

        out[i] = (uint8_t)((hi << 4) | lo);
    }

    return true;
}

void network_analyzer_bssid_to_string(const uint8_t bssid[6], char *buffer, size_t buffer_size)
{
    if (buffer_size == 0) {
        return;
    }

    snprintf(buffer,
             buffer_size,
             "%02X:%02X:%02X:%02X:%02X:%02X",
             bssid[0],
             bssid[1],
             bssid[2],
             bssid[3],
             bssid[4],
             bssid[5]);
}

const char *network_analyzer_auth_mode_name(wifi_auth_mode_t auth_mode)
{
    switch (auth_mode) {
    case WIFI_AUTH_OPEN:
        return "OPEN";
    case WIFI_AUTH_OWE:
        return "OWE";
    case WIFI_AUTH_WEP:
        return "WEP";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    case WIFI_AUTH_WAPI_PSK:
        return "WAPI";
    case WIFI_AUTH_WPA3_ENT_192:
        return "WPA3-ENT-192";
    case WIFI_AUTH_DPP:
        return "DPP";
    case WIFI_AUTH_WPA3_ENTERPRISE:
        return "WPA3-ENT";
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
        return "WPA2/WPA3-ENT";
    case WIFI_AUTH_WPA_ENTERPRISE:
        return "WPA-ENT";
    default:
        return "UNKNOWN";
    }
}

const char *network_analyzer_secondary_channel_api_name(wifi_second_chan_t second)
{
    switch (second) {
    case WIFI_SECOND_CHAN_NONE:
        return "none";
    case WIFI_SECOND_CHAN_ABOVE:
        return "above";
    case WIFI_SECOND_CHAN_BELOW:
        return "below";
    default:
        return "unknown";
    }
}

const char *network_analyzer_secondary_channel_label(wifi_second_chan_t second)
{
    switch (second) {
    case WIFI_SECOND_CHAN_NONE:
        return "HT20";
    case WIFI_SECOND_CHAN_ABOVE:
        return "HT40+";
    case WIFI_SECOND_CHAN_BELOW:
        return "HT40-";
    default:
        return "?";
    }
}

const char *network_analyzer_display_ssid(const observed_ap_t *ap)
{
    return ap->ssid[0] ? ap->ssid : "<hidden>";
}

void network_analyzer_phy_modes_string(const observed_ap_t *ap, char *buffer, size_t buffer_size)
{
    if (buffer_size == 0) {
        return;
    }

    buffer[0] = '\0';

    if (ap->supports_11b) {
        strncat(buffer, "11b/", buffer_size - strlen(buffer) - 1);
    }
    if (ap->supports_11g) {
        strncat(buffer, "11g/", buffer_size - strlen(buffer) - 1);
    }
    if (ap->supports_11n) {
        strncat(buffer, "11n/", buffer_size - strlen(buffer) - 1);
    }
    if (ap->supports_11ax) {
        strncat(buffer, "11ax/", buffer_size - strlen(buffer) - 1);
    }

    size_t length = strlen(buffer);
    if (length > 0) {
        buffer[length - 1] = '\0';
    } else {
        snprintf(buffer, buffer_size, "unknown");
    }
}

void rssi_history_init(rssi_history_t *history)
{
    memset(history, 0, sizeof(*history));
}

void rssi_history_add(rssi_history_t *history, uint32_t timestamp_ms, int8_t rssi)
{
    history->samples[history->write_index].timestamp_ms = timestamp_ms;
    history->samples[history->write_index].rssi = rssi;
    history->write_index = (uint8_t)((history->write_index + 1) % OBSERVATORY_RSSI_HISTORY_SIZE);

    if (history->sample_count < OBSERVATORY_RSSI_HISTORY_SIZE) {
        history->sample_count++;
    }
}

bool rssi_history_average(const rssi_history_t *history, int8_t *average)
{
    if (history->sample_count == 0) {
        return false;
    }

    int32_t sum = 0;
    for (uint8_t i = 0; i < history->sample_count; i++) {
        sum += history->samples[i].rssi;
    }

    *average = (int8_t)(sum / history->sample_count);
    return true;
}

bool rssi_history_min_max(const rssi_history_t *history, int8_t *min_rssi, int8_t *max_rssi)
{
    if (history->sample_count == 0) {
        return false;
    }

    int8_t min_value = history->samples[0].rssi;
    int8_t max_value = history->samples[0].rssi;

    for (uint8_t i = 1; i < history->sample_count; i++) {
        if (history->samples[i].rssi < min_value) {
            min_value = history->samples[i].rssi;
        }
        if (history->samples[i].rssi > max_value) {
            max_value = history->samples[i].rssi;
        }
    }

    *min_rssi = min_value;
    *max_rssi = max_value;
    return true;
}

uint8_t rssi_history_stability_percent(const rssi_history_t *history)
{
    if (history->sample_count < 2) {
        return 100;
    }

    uint8_t oldest_index = 0;
    if (history->sample_count == OBSERVATORY_RSSI_HISTORY_SIZE) {
        oldest_index = history->write_index;
    }

    uint16_t total_delta = 0;
    int8_t previous = history->samples[oldest_index].rssi;

    for (uint8_t offset = 1; offset < history->sample_count; offset++) {
        uint8_t index = (uint8_t)((oldest_index + offset) % OBSERVATORY_RSSI_HISTORY_SIZE);
        int8_t current = history->samples[index].rssi;
        total_delta += (uint16_t)abs((int)current - (int)previous);
        previous = current;
    }

    uint16_t average_delta = total_delta / (history->sample_count - 1);
    if (average_delta >= 12) {
        return 0;
    }

    return (uint8_t)(100 - (average_delta * 8));
}

void network_analyzer_analyze_channels(const tracked_ap_t *tracked_aps,
                                       uint16_t tracked_count,
                                       channel_analysis_t channels[OBSERVATORY_CHANNEL_COUNT],
                                       uint8_t *recommended_channel)
{
    channel_accumulator_t stats[OBSERVATORY_CHANNEL_COUNT] = {0};
    for (uint8_t i = 0; i < OBSERVATORY_CHANNEL_COUNT; i++) {
        stats[i].channel = (uint8_t)(i + 1);
        stats[i].strongest_rssi = -128;
    }

    for (uint16_t i = 0; i < tracked_count; i++) {
        add_ap_to_channel_stats(stats, &tracked_aps[i]);
    }

    uint8_t best_channel = 1;
    uint32_t best_score = UINT32_MAX;

    for (uint8_t i = 0; i < OBSERVATORY_CHANNEL_COUNT; i++) {
        uint8_t interference = interference_percent(stats[i].interference_units);
        uint8_t stability = channel_stability_percent(&stats[i]);
        uint32_t score = ((uint32_t)interference * 12U) +
                         ((uint32_t)stats[i].ap_count * 8U) +
                         ((uint32_t)(100U - stability) * 2U) +
                         ((uint32_t)stats[i].wide_channel_count * 10U);

        channels[i].channel = stats[i].channel;
        channels[i].ap_count = stats[i].ap_count;
        channels[i].strongest_rssi = stats[i].strongest_rssi;
        channels[i].wide_channel_count = stats[i].wide_channel_count;
        channels[i].observed_interference = interference;
        channels[i].stability = stability;
        channels[i].score = (uint16_t)(score > 1000U ? 1000U : score);
        snprintf(channels[i].rating, sizeof(channels[i].rating), "%s", rating_for(interference, stability));

        if (stats[i].channel <= OBSERVATORY_RECOMMENDATION_MAX_CHANNEL && score < best_score) {
            best_score = score;
            best_channel = stats[i].channel;
        }
    }

    if (recommended_channel != NULL) {
        *recommended_channel = best_channel;
    }
}
