#include "observatory_state.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#define OBSERVATORY_MIN_SCAN_INTERVAL_MS 5000U
#define OBSERVATORY_MAX_SCAN_INTERVAL_MS 60000U

#ifdef CONFIG_OBSERVATORY_SHOW_HIDDEN
#define OBSERVATORY_DEFAULT_SHOW_HIDDEN true
#else
#define OBSERVATORY_DEFAULT_SHOW_HIDDEN false
#endif

static observatory_snapshot_t s_snapshot;
static SemaphoreHandle_t s_state_mutex;
static uint32_t s_next_event_id = 1;

static uint16_t clamp_max_records(uint16_t max_records)
{
    if (max_records == 0) {
        return 1;
    }
    if (max_records > OBSERVATORY_MAX_APS) {
        return OBSERVATORY_MAX_APS;
    }

    return max_records;
}

static bool same_non_empty_ssid(const char *left, const char *right)
{
    return left[0] != '\0' && right[0] != '\0' && strcmp(left, right) == 0;
}

static uint32_t elapsed_ms(uint32_t now_ms, uint32_t then_ms)
{
    return now_ms - then_ms;
}

static tracked_ap_t *find_tracked_ap(const uint8_t bssid[6])
{
    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        if (network_analyzer_bssid_equal(s_snapshot.tracked_aps[i].ap.bssid, bssid)) {
            return &s_snapshot.tracked_aps[i];
        }
    }

    return NULL;
}

static bool ssid_already_known(const observed_ap_t *ap)
{
    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        if (!network_analyzer_bssid_equal(s_snapshot.tracked_aps[i].ap.bssid, ap->bssid) &&
            same_non_empty_ssid(s_snapshot.tracked_aps[i].ap.ssid, ap->ssid)) {
            return true;
        }
    }

    return false;
}

static void remove_tracked_ap_at(uint16_t index)
{
    if (index >= s_snapshot.tracked_count) {
        return;
    }

    if (index + 1U < s_snapshot.tracked_count) {
        memmove(&s_snapshot.tracked_aps[index],
                &s_snapshot.tracked_aps[index + 1U],
                sizeof(s_snapshot.tracked_aps[0]) * (s_snapshot.tracked_count - index - 1U));
    }
    s_snapshot.tracked_count--;
}

static int find_evictable_tracked_ap(uint32_t now_ms)
{
    int best_index = -1;
    uint32_t best_score = 0;

    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        const tracked_ap_t *tracked = &s_snapshot.tracked_aps[i];
        if (tracked->pinned || tracked->seen_in_current_scan) {
            continue;
        }

        uint32_t age_ms = elapsed_ms(now_ms, tracked->ap.last_seen_ms);
        bool eligible = tracked->missed_count >= OBSERVATORY_DISAPPEARED_AFTER_MISSED ||
                        age_ms >= OBSERVATORY_EVICT_AFTER_MS;
        if (!eligible) {
            continue;
        }

        uint32_t score = (tracked->missed_count * 1000U) + (age_ms / 1000U);
        if (score > best_score) {
            best_score = score;
            best_index = i;
        }
    }

    return best_index;
}

static void append_event_raw(uint32_t timestamp_ms,
                             const char *type,
                             const char *severity,
                             const char *bssid,
                             const char *ssid,
                             const char *message)
{
    if (s_snapshot.event_count == OBSERVATORY_MAX_EVENTS) {
        memmove(&s_snapshot.events[0],
                &s_snapshot.events[1],
                sizeof(s_snapshot.events[0]) * (OBSERVATORY_MAX_EVENTS - 1));
        s_snapshot.event_count--;
    }

    observatory_event_t *event = &s_snapshot.events[s_snapshot.event_count++];
    memset(event, 0, sizeof(*event));

    event->id = s_next_event_id++;
    event->timestamp_ms = timestamp_ms;
    snprintf(event->type, sizeof(event->type), "%s", type);
    snprintf(event->severity, sizeof(event->severity), "%s", severity);
    snprintf(event->bssid, sizeof(event->bssid), "%s", bssid != NULL ? bssid : "");
    snprintf(event->ssid, sizeof(event->ssid), "%s", ssid != NULL ? ssid : "");
    snprintf(event->message, sizeof(event->message), "%s", message);
}

static void append_event_for_ap(uint32_t timestamp_ms,
                                const observed_ap_t *ap,
                                const char *type,
                                const char *severity,
                                const char *format,
                                ...)
{
    char bssid[18];
    char message[OBSERVATORY_EVENT_MESSAGE_LEN];
    network_analyzer_bssid_to_string(ap->bssid, bssid, sizeof(bssid));

    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    append_event_raw(timestamp_ms, type, severity, bssid, network_analyzer_display_ssid(ap), message);
}

static void update_existing_ap(tracked_ap_t *tracked, const observed_ap_t *current)
{
    observed_ap_t previous = tracked->ap;
    uint32_t missed_before_update = tracked->missed_count;

    if (tracked->disappearance_reported) {
        append_event_for_ap(current->last_seen_ms,
                            current,
                            "ap_returned",
                            "info",
                            "Access point returned after %" PRIu32 " missed scan(s)",
                            missed_before_update);
    }

    if (previous.primary_channel != current->primary_channel ||
        previous.secondary_channel != current->secondary_channel) {
        append_event_for_ap(current->last_seen_ms,
                            current,
                            "channel_changed",
                            "info",
                            "Access point moved from channel %u/%s to %u/%s",
                            (unsigned)previous.primary_channel,
                            network_analyzer_secondary_channel_label(previous.secondary_channel),
                            (unsigned)current->primary_channel,
                            network_analyzer_secondary_channel_label(current->secondary_channel));
    }

    if (previous.auth_mode != current->auth_mode) {
        append_event_for_ap(current->last_seen_ms,
                            current,
                            "security_changed",
                            "warning",
                            "Security changed from %s to %s",
                            network_analyzer_auth_mode_name(previous.auth_mode),
                            network_analyzer_auth_mode_name(current->auth_mode));
    }

    int rssi_delta = (int)current->rssi - (int)previous.rssi;
    if (rssi_delta <= -OBSERVATORY_RSSI_CHANGE_DB) {
        append_event_for_ap(current->last_seen_ms,
                            current,
                            "rssi_drop",
                            "warning",
                            "Signal dropped from %d dBm to %d dBm",
                            previous.rssi,
                            current->rssi);
    } else if (rssi_delta >= OBSERVATORY_RSSI_CHANGE_DB) {
        append_event_for_ap(current->last_seen_ms,
                            current,
                            "rssi_recovered",
                            "info",
                            "Signal recovered from %d dBm to %d dBm",
                            previous.rssi,
                            current->rssi);
    }

    tracked->ap = *current;
    tracked->ap.first_seen_ms = previous.first_seen_ms;
    tracked->ap.seen_count = previous.seen_count + 1;
    tracked->seen_in_current_scan = true;
    tracked->disappearance_reported = false;
    tracked->missed_count = 0;
    rssi_history_add(&tracked->rssi_history, current->last_seen_ms, current->rssi);
}

static void add_new_ap(const observed_ap_t *ap)
{
    if (s_snapshot.tracked_count >= OBSERVATORY_MAX_APS) {
        int evict_index = find_evictable_tracked_ap(ap->last_seen_ms);
        if (evict_index >= 0) {
            append_event_for_ap(ap->last_seen_ms,
                                &s_snapshot.tracked_aps[evict_index].ap,
                                "ap_evicted",
                                "notice",
                                "Old BSSID history evicted after %" PRIu32 " missed scan(s)",
                                s_snapshot.tracked_aps[evict_index].missed_count);
            remove_tracked_ap_at((uint16_t)evict_index);
        } else {
            append_event_for_ap(ap->last_seen_ms,
                                ap,
                                "scan_failed",
                                "error",
                                "Access point table is full; no stale BSSID can be evicted");
            return;
        }
    }

    if (ssid_already_known(ap)) {
        append_event_for_ap(ap->last_seen_ms,
                            ap,
                            "same_ssid_new_bssid",
                            "notice",
                            "SSID anomaly detected: a new BSSID is using an already known SSID");
    }

    tracked_ap_t *tracked = &s_snapshot.tracked_aps[s_snapshot.tracked_count++];
    memset(tracked, 0, sizeof(*tracked));
    tracked->ap = *ap;
    tracked->seen_in_current_scan = true;
    tracked->ssid_peer_count = 1;
    rssi_history_init(&tracked->rssi_history);
    rssi_history_add(&tracked->rssi_history, ap->last_seen_ms, ap->rssi);

    append_event_for_ap(ap->last_seen_ms,
                        ap,
                        "ap_discovered",
                        "info",
                        "New access point detected on channel %u",
                        (unsigned)ap->primary_channel);
}

static void detect_disappeared_aps(uint32_t timestamp_ms)
{
    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        tracked_ap_t *tracked = &s_snapshot.tracked_aps[i];
        if (!tracked->seen_in_current_scan) {
            tracked->missed_count++;
        }

        bool missing_long_enough = tracked->missed_count >= OBSERVATORY_DISAPPEARED_AFTER_MISSED ||
                                   elapsed_ms(timestamp_ms, tracked->ap.last_seen_ms) >= OBSERVATORY_DISAPPEARED_AFTER_MS;
        if (!tracked->seen_in_current_scan &&
            !tracked->disappearance_reported &&
            missing_long_enough) {
            append_event_for_ap(timestamp_ms,
                                &tracked->ap,
                                "ap_disappeared",
                                "warning",
                                "Access point disappeared after %" PRIu32 " missed scan(s); last signal was %d dBm",
                                tracked->missed_count,
                                tracked->ap.rssi);
            tracked->disappearance_reported = true;
        }
    }
}

static void detect_duplicate_ssids(uint32_t timestamp_ms)
{
    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        const tracked_ap_t *left = &s_snapshot.tracked_aps[i];
        if (!left->seen_in_current_scan || left->ap.ssid[0] == '\0') {
            continue;
        }

        bool already_reported = false;
        for (uint16_t previous = 0; previous < i; previous++) {
            const tracked_ap_t *candidate = &s_snapshot.tracked_aps[previous];
            if (candidate->seen_in_current_scan &&
                same_non_empty_ssid(candidate->ap.ssid, left->ap.ssid)) {
                already_reported = true;
                break;
            }
        }
        if (already_reported) {
            continue;
        }

        uint16_t same_ssid_count = 0;
        uint16_t previous_peer_count = 1;
        for (uint16_t j = 0; j < s_snapshot.tracked_count; j++) {
            const tracked_ap_t *right = &s_snapshot.tracked_aps[j];
            if (!same_non_empty_ssid(left->ap.ssid, right->ap.ssid)) {
                continue;
            }
            if (right->ssid_peer_count > previous_peer_count) {
                previous_peer_count = right->ssid_peer_count;
            }
            if (right->seen_in_current_scan) {
                same_ssid_count++;
            }
        }

        if (same_ssid_count > 1 && same_ssid_count > previous_peer_count) {
            char message[OBSERVATORY_EVENT_MESSAGE_LEN];
            snprintf(message,
                     sizeof(message),
                     "SSID anomaly detected: %" PRIu16 " current BSSIDs share this SSID",
                     same_ssid_count);
            append_event_raw(timestamp_ms,
                             "same_ssid_new_bssid",
                             "notice",
                             "",
                             left->ap.ssid,
                             message);
        }

        for (uint16_t j = 0; j < s_snapshot.tracked_count; j++) {
            tracked_ap_t *right = &s_snapshot.tracked_aps[j];
            if (same_non_empty_ssid(left->ap.ssid, right->ap.ssid)) {
                right->ssid_peer_count = same_ssid_count;
            }
        }
    }
}

static void rebuild_current_access_points(void)
{
    s_snapshot.ap_count = 0;

    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        if (!s_snapshot.tracked_aps[i].seen_in_current_scan) {
            continue;
        }
        if (s_snapshot.ap_count >= OBSERVATORY_MAX_APS) {
            break;
        }

        s_snapshot.access_points[s_snapshot.ap_count++] = s_snapshot.tracked_aps[i].ap;
    }
}

esp_err_t observatory_state_init(const char *device_name)
{
    if (s_state_mutex == NULL) {
        s_state_mutex = xSemaphoreCreateMutex();
        if (s_state_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    snprintf(s_snapshot.device_name, sizeof(s_snapshot.device_name), "%s", device_name);
    s_snapshot.config.scan_interval_ms = CONFIG_OBSERVATORY_SCAN_INTERVAL_MS;
    s_snapshot.config.auto_scan_enabled = true;
    s_snapshot.config.active_scan = true;
    s_snapshot.config.show_hidden = OBSERVATORY_DEFAULT_SHOW_HIDDEN;
    s_snapshot.config.max_records = clamp_max_records(CONFIG_OBSERVATORY_MAX_AP_RECORDS);
    network_analyzer_analyze_channels(s_snapshot.tracked_aps,
                                      s_snapshot.tracked_count,
                                      s_snapshot.channels,
                                      &s_snapshot.recommended_channel);
    xSemaphoreGive(s_state_mutex);

    return ESP_OK;
}

void observatory_state_set_scan_started(uint32_t started_ms)
{
    if (s_state_mutex == NULL) {
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_snapshot.scan_in_progress = true;
    s_snapshot.scan_started_ms = started_ms;
    s_snapshot.last_error = ESP_OK;
    xSemaphoreGive(s_state_mutex);
}

void observatory_state_publish_scan(const observed_ap_t *current_aps,
                                    uint16_t total_found,
                                    uint16_t returned_count,
                                    bool truncated,
                                    uint32_t started_ms,
                                    uint32_t duration_ms)
{
    if (s_state_mutex == NULL) {
        return;
    }

    uint32_t completed_ms = started_ms + duration_ms;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);

    s_snapshot.scan_id++;
    s_snapshot.scan_started_ms = started_ms;
    s_snapshot.scan_completed_ms = completed_ms;
    s_snapshot.scan_duration_ms = duration_ms;
    s_snapshot.scan_in_progress = false;
    s_snapshot.data_valid = true;
    s_snapshot.results_truncated = truncated;
    s_snapshot.total_found = total_found;
    s_snapshot.last_error = ESP_OK;

    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        s_snapshot.tracked_aps[i].seen_in_current_scan = false;
    }

    for (uint16_t i = 0; i < returned_count; i++) {
        tracked_ap_t *tracked = find_tracked_ap(current_aps[i].bssid);
        if (tracked == NULL) {
            add_new_ap(&current_aps[i]);
        } else {
            update_existing_ap(tracked, &current_aps[i]);
        }
    }

    detect_disappeared_aps(completed_ms);
    detect_duplicate_ssids(completed_ms);

    for (uint16_t i = 0; i < s_snapshot.tracked_count; i++) {
        s_snapshot.tracked_aps[i].seen_in_previous_scan = s_snapshot.tracked_aps[i].seen_in_current_scan;
    }

    rebuild_current_access_points();
    network_analyzer_analyze_channels(s_snapshot.tracked_aps,
                                      s_snapshot.tracked_count,
                                      s_snapshot.channels,
                                      &s_snapshot.recommended_channel);

    xSemaphoreGive(s_state_mutex);
}

void observatory_state_record_scan_error(uint32_t timestamp_ms, esp_err_t err, const char *message)
{
    if (s_state_mutex == NULL) {
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_snapshot.scan_in_progress = false;
    s_snapshot.last_error = err;
    append_event_raw(timestamp_ms,
                     "scan_failed",
                     "error",
                     "",
                     "",
                     message != NULL ? message : "Wi-Fi scan failed");
    xSemaphoreGive(s_state_mutex);
}

bool observatory_state_copy_snapshot(observatory_snapshot_t *out)
{
    if (s_state_mutex == NULL || out == NULL) {
        return false;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    *out = s_snapshot;
    xSemaphoreGive(s_state_mutex);

    return true;
}

observatory_runtime_config_t observatory_state_get_config(void)
{
    observatory_runtime_config_t config = {
        .scan_interval_ms = CONFIG_OBSERVATORY_SCAN_INTERVAL_MS,
        .auto_scan_enabled = true,
        .active_scan = true,
        .show_hidden = OBSERVATORY_DEFAULT_SHOW_HIDDEN,
        .max_records = CONFIG_OBSERVATORY_MAX_AP_RECORDS,
    };

    if (s_state_mutex == NULL) {
        return config;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    config = s_snapshot.config;
    xSemaphoreGive(s_state_mutex);

    return config;
}

esp_err_t observatory_state_update_config(const observatory_runtime_config_t *config)
{
    if (s_state_mutex == NULL || config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (config->scan_interval_ms < OBSERVATORY_MIN_SCAN_INTERVAL_MS ||
        config->scan_interval_ms > OBSERVATORY_MAX_SCAN_INTERVAL_MS ||
        config->max_records == 0 ||
        config->max_records > OBSERVATORY_MAX_APS) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_snapshot.config = *config;
    s_snapshot.config.max_records = clamp_max_records(config->max_records);
    xSemaphoreGive(s_state_mutex);

    return ESP_OK;
}

bool observatory_state_is_scan_in_progress(void)
{
    if (s_state_mutex == NULL) {
        return false;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool in_progress = s_snapshot.scan_in_progress;
    xSemaphoreGive(s_state_mutex);

    return in_progress;
}

uint32_t observatory_state_next_scan_id_hint(void)
{
    if (s_state_mutex == NULL) {
        return 1;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint32_t next_scan_id = s_snapshot.scan_id + 1;
    xSemaphoreGive(s_state_mutex);

    return next_scan_id;
}
