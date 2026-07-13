#include "observed_ap.h"

#include <stdio.h>
#include <string.h>

void observed_ap_from_record(const wifi_ap_record_t *record, uint32_t now_ms, observed_ap_t *out)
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

bool observed_ap_bssid_equal(const uint8_t left[6], const uint8_t right[6])
{
    return memcmp(left, right, 6) == 0;
}

void bssid_to_string(const uint8_t bssid[6], char *buffer, size_t buffer_size)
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

const char *auth_mode_name(wifi_auth_mode_t auth_mode)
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

const char *secondary_channel_name(wifi_second_chan_t second)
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

void phy_modes_string(const observed_ap_t *ap, char *buffer, size_t buffer_size)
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

const char *display_ssid(const observed_ap_t *ap)
{
    return ap->ssid[0] ? ap->ssid : "<hidden>";
}
