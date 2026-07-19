#ifndef WIFI_SCANNER_H
#define WIFI_SCANNER_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef void (*wifi_scanner_update_callback_t)(uint32_t scan_id);

esp_err_t wifi_scanner_init(void);
esp_err_t wifi_scanner_start(void);
esp_err_t wifi_scanner_request_scan(void);
esp_err_t wifi_scanner_notify_config_changed(void);
bool wifi_scanner_is_busy(void);
bool wifi_scanner_is_scan_queued(void);
bool wifi_scanner_uses_default_password(void);
bool wifi_scanner_admin_token_matches(const char *token);
const char *wifi_scanner_device_name(void);
void wifi_scanner_set_update_callback(wifi_scanner_update_callback_t callback);

#endif
