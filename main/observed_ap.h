#ifndef OBSERVED_AP_H
#define OBSERVED_AP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "observatory_types.h"

void observed_ap_from_record(const wifi_ap_record_t *record, uint32_t now_ms, observed_ap_t *out);
bool observed_ap_bssid_equal(const uint8_t left[6], const uint8_t right[6]);
void bssid_to_string(const uint8_t bssid[6], char *buffer, size_t buffer_size);
const char *auth_mode_name(wifi_auth_mode_t auth_mode);
const char *secondary_channel_name(wifi_second_chan_t second);
void phy_modes_string(const observed_ap_t *ap, char *buffer, size_t buffer_size);
const char *display_ssid(const observed_ap_t *ap);

#endif
