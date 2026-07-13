#include "event_detector.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "observed_ap.h"
#include "rssi_history.h"

static tracked_ap_t *find_tracked_ap_mutable(observatory_state_t *state, const uint8_t bssid[6])
{
    for (uint16_t i = 0; i < state->ap_count; i++) {
        if (observed_ap_bssid_equal(state->aps[i].ap.bssid, bssid)) {
            return &state->aps[i];
        }
    }

    return NULL;
}

const tracked_ap_t *observatory_find_tracked_ap(const observatory_state_t *state, const uint8_t bssid[6])
{
    for (uint16_t i = 0; i < state->ap_count; i++) {
        if (observed_ap_bssid_equal(state->aps[i].ap.bssid, bssid)) {
            return &state->aps[i];
        }
    }

    return NULL;
}

static bool same_non_empty_ssid(const char *left, const char *right)
{
    return left[0] != '\0' && right[0] != '\0' && strcmp(left, right) == 0;
}

static void print_event_prefix(const char *event_name, const observed_ap_t *ap)
{
    char bssid[18];
    bssid_to_string(ap->bssid, bssid, sizeof(bssid));
    printf("EVENT %-18s SSID=%s BSSID=%s ", event_name, display_ssid(ap), bssid);
}

static bool ssid_already_known(const observatory_state_t *state, const observed_ap_t *ap)
{
    for (uint16_t i = 0; i < state->ap_count; i++) {
        if (!observed_ap_bssid_equal(state->aps[i].ap.bssid, ap->bssid) &&
            same_non_empty_ssid(state->aps[i].ap.ssid, ap->ssid)) {
            return true;
        }
    }

    return false;
}

static void update_existing_ap(tracked_ap_t *tracked, const observed_ap_t *current)
{
    observed_ap_t previous = tracked->ap;

    if (!tracked->seen_in_previous_scan) {
        print_event_prefix("BSSID reappeared", current);
        printf("after %" PRIu32 " missed scan(s)\n", tracked->missed_count);
    }

    if (previous.primary_channel != current->primary_channel ||
        previous.secondary_channel != current->secondary_channel) {
        print_event_prefix("Channel changed", current);
        printf("%u/%s -> %u/%s\n",
               (unsigned)previous.primary_channel,
               secondary_channel_name(previous.secondary_channel),
               (unsigned)current->primary_channel,
               secondary_channel_name(current->secondary_channel));
    }

    if (previous.auth_mode != current->auth_mode) {
        print_event_prefix("Security changed", current);
        printf("%s -> %s\n", auth_mode_name(previous.auth_mode), auth_mode_name(current->auth_mode));
    }

    int rssi_delta = abs((int)current->rssi - (int)previous.rssi);
    if (rssi_delta >= OBSERVATORY_RSSI_CHANGE_DB) {
        print_event_prefix("RSSI jump", current);
        printf("%d dBm -> %d dBm (%+d dB)\n",
               previous.rssi,
               current->rssi,
               (int)current->rssi - (int)previous.rssi);
    }

    tracked->ap = *current;
    tracked->ap.first_seen_ms = previous.first_seen_ms;
    tracked->ap.seen_count = previous.seen_count + 1;
    tracked->seen_in_current_scan = true;
    tracked->missed_count = 0;
    rssi_history_add(&tracked->rssi_history, current->rssi);
}

static void add_new_ap(observatory_state_t *state, const observed_ap_t *ap)
{
    if (state->ap_count >= OBSERVATORY_MAX_APS) {
        print_event_prefix("Capacity full", ap);
        printf("not tracked; increase OBSERVATORY_MAX_APS\n");
        return;
    }

    if (ssid_already_known(state, ap)) {
        print_event_prefix("New BSSID for SSID", ap);
        printf("SSID anomaly detected\n");
    }

    tracked_ap_t *tracked = &state->aps[state->ap_count++];
    memset(tracked, 0, sizeof(*tracked));
    tracked->ap = *ap;
    tracked->seen_in_current_scan = true;
    tracked->missed_count = 0;
    rssi_history_init(&tracked->rssi_history);
    rssi_history_add(&tracked->rssi_history, ap->rssi);

    print_event_prefix("New BSSID", ap);
    printf("channel=%u security=%s rssi=%d dBm\n",
           (unsigned)ap->primary_channel,
           auth_mode_name(ap->auth_mode),
           ap->rssi);
}

static void detect_disappeared_aps(observatory_state_t *state)
{
    for (uint16_t i = 0; i < state->ap_count; i++) {
        tracked_ap_t *tracked = &state->aps[i];
        if (!tracked->seen_in_current_scan) {
            tracked->missed_count++;
        }

        if (tracked->seen_in_previous_scan && !tracked->seen_in_current_scan) {
            print_event_prefix("BSSID disappeared", &tracked->ap);
            printf("last_rssi=%d dBm last_channel=%u\n",
                   tracked->ap.rssi,
                   (unsigned)tracked->ap.primary_channel);
        }
    }
}

static void detect_duplicate_ssids(const observatory_state_t *state)
{
    for (uint16_t i = 0; i < state->ap_count; i++) {
        const tracked_ap_t *left = &state->aps[i];
        if (!left->seen_in_current_scan || left->ap.ssid[0] == '\0') {
            continue;
        }

        bool already_reported = false;
        for (uint16_t previous = 0; previous < i; previous++) {
            const tracked_ap_t *candidate = &state->aps[previous];
            if (candidate->seen_in_current_scan &&
                same_non_empty_ssid(candidate->ap.ssid, left->ap.ssid)) {
                already_reported = true;
                break;
            }
        }

        if (already_reported) {
            continue;
        }

        uint16_t same_ssid_count = 1;
        for (uint16_t j = (uint16_t)(i + 1); j < state->ap_count; j++) {
            const tracked_ap_t *right = &state->aps[j];
            if (right->seen_in_current_scan &&
                same_non_empty_ssid(left->ap.ssid, right->ap.ssid)) {
                same_ssid_count++;
            }
        }

        if (same_ssid_count > 1) {
            printf("EVENT SSID anomaly detected SSID=%s current_bssid_count=%" PRIu16 "\n",
                   left->ap.ssid,
                   same_ssid_count);
        }
    }
}

void observatory_state_init(observatory_state_t *state)
{
    memset(state, 0, sizeof(*state));
}

void observatory_state_update(observatory_state_t *state,
                              const observed_ap_t *current_aps,
                              uint16_t current_count)
{
    state->scan_count++;

    for (uint16_t i = 0; i < state->ap_count; i++) {
        state->aps[i].seen_in_current_scan = false;
    }

    printf("\nEvents for scan #%" PRIu32 "\n", state->scan_count);

    for (uint16_t i = 0; i < current_count; i++) {
        tracked_ap_t *tracked = find_tracked_ap_mutable(state, current_aps[i].bssid);
        if (tracked == NULL) {
            add_new_ap(state, &current_aps[i]);
        } else {
            update_existing_ap(tracked, &current_aps[i]);
        }
    }

    detect_disappeared_aps(state);
    detect_duplicate_ssids(state);

    for (uint16_t i = 0; i < state->ap_count; i++) {
        state->aps[i].seen_in_previous_scan = state->aps[i].seen_in_current_scan;
    }
}

void observatory_print_current_aps(const observatory_state_t *state)
{
    printf("\nCurrent access points\n");
    printf("%-24s %-17s %5s %3s %-5s %-18s %-12s %5s %5s %6s\n",
           "SSID",
           "BSSID",
           "RSSI",
           "CH",
           "SEC",
           "PHY",
           "SECURITY",
           "SEEN",
           "AVG",
           "STAB");

    for (uint16_t i = 0; i < state->ap_count; i++) {
        const tracked_ap_t *tracked = &state->aps[i];
        if (!tracked->seen_in_current_scan) {
            continue;
        }

        char bssid[18];
        char phy[24];
        bssid_to_string(tracked->ap.bssid, bssid, sizeof(bssid));
        phy_modes_string(&tracked->ap, phy, sizeof(phy));

        int8_t average_rssi = tracked->ap.rssi;
        (void)rssi_history_average(&tracked->rssi_history, &average_rssi);

        printf("%-24.24s %-17s %5d %3u %-5s %-18.18s %-12s %5" PRIu32 " %5d %5u%%\n",
               display_ssid(&tracked->ap),
               bssid,
               tracked->ap.rssi,
               (unsigned)tracked->ap.primary_channel,
               secondary_channel_name(tracked->ap.secondary_channel),
               phy,
               auth_mode_name(tracked->ap.auth_mode),
               tracked->ap.seen_count,
               average_rssi,
               (unsigned)rssi_history_stability_percent(&tracked->rssi_history));
    }
}
