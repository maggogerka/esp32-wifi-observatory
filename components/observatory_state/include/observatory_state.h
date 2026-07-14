#ifndef OBSERVATORY_STATE_H
#define OBSERVATORY_STATE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "network_analyzer.h"

typedef struct {
    uint32_t scan_interval_ms;
    bool auto_scan_enabled;
    bool active_scan;
    bool show_hidden;
    uint16_t max_records;
} observatory_runtime_config_t;

typedef struct {
    char device_name[OBSERVATORY_DEVICE_NAME_LEN];

    uint32_t scan_id;
    uint32_t scan_started_ms;
    uint32_t scan_completed_ms;
    uint32_t scan_duration_ms;
    bool scan_in_progress;
    bool data_valid;
    bool results_truncated;
    esp_err_t last_error;

    uint16_t total_found;
    uint16_t ap_count;
    observed_ap_t access_points[OBSERVATORY_MAX_APS];

    uint16_t tracked_count;
    tracked_ap_t tracked_aps[OBSERVATORY_MAX_APS];

    uint8_t recommended_channel;
    channel_analysis_t channels[OBSERVATORY_CHANNEL_COUNT];

    uint16_t event_count;
    observatory_event_t events[OBSERVATORY_MAX_EVENTS];

    observatory_runtime_config_t config;
} observatory_snapshot_t;

esp_err_t observatory_state_init(const char *device_name);
void observatory_state_set_scan_started(uint32_t started_ms);
void observatory_state_publish_scan(const observed_ap_t *current_aps,
                                    uint16_t total_found,
                                    uint16_t returned_count,
                                    bool truncated,
                                    uint32_t started_ms,
                                    uint32_t duration_ms);
void observatory_state_record_scan_error(uint32_t timestamp_ms, esp_err_t err, const char *message);

bool observatory_state_copy_snapshot(observatory_snapshot_t *out);
observatory_runtime_config_t observatory_state_get_config(void);
esp_err_t observatory_state_update_config(const observatory_runtime_config_t *config);
bool observatory_state_is_scan_in_progress(void);
uint32_t observatory_state_next_scan_id_hint(void);

#endif
