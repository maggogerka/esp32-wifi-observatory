#include "channel_analysis.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#include "rssi_history.h"

typedef struct {
    uint8_t channel;
    uint8_t ap_count;
    int8_t strongest_rssi;
    uint8_t wide_channel_count;
    uint32_t interference_units;
    uint16_t stability_total;
    uint8_t stability_count;
} channel_stats_t;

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

static const char *channel_rating(uint8_t interference, uint8_t stability)
{
    if (interference >= 65 || stability < 45) {
        return "POOR";
    }
    if (interference >= 35 || stability < 70) {
        return "FAIR";
    }

    return "GOOD";
}

static uint8_t channel_stability_percent(const channel_stats_t *stats)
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

static void add_ap_to_channel_stats(channel_stats_t *stats, const tracked_ap_t *tracked)
{
    const observed_ap_t *ap = &tracked->ap;
    if (ap->primary_channel < 1 || ap->primary_channel > OBSERVATORY_MAX_2G_CHANNEL) {
        return;
    }

    channel_stats_t *primary = &stats[ap->primary_channel - 1];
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

static uint8_t recommended_channel(const channel_stats_t *stats)
{
    uint8_t best_channel = 1;
    uint32_t best_score = UINT32_MAX;

    for (uint8_t i = 0; i < OBSERVATORY_MAX_2G_CHANNEL; i++) {
        uint8_t interference = interference_percent(stats[i].interference_units);
        uint8_t stability = channel_stability_percent(&stats[i]);
        uint32_t score = ((uint32_t)interference * 12U) +
                         ((uint32_t)stats[i].ap_count * 8U) +
                         ((uint32_t)(100U - stability) * 2U) +
                         ((uint32_t)stats[i].wide_channel_count * 10U);

        if (score < best_score) {
            best_score = score;
            best_channel = stats[i].channel;
        }
    }

    return best_channel;
}

void channel_analysis_print(const observatory_state_t *state)
{
    channel_stats_t stats[OBSERVATORY_MAX_2G_CHANNEL] = {0};
    for (uint8_t i = 0; i < OBSERVATORY_MAX_2G_CHANNEL; i++) {
        stats[i].channel = (uint8_t)(i + 1);
        stats[i].strongest_rssi = -128;
    }

    for (uint16_t i = 0; i < state->ap_count; i++) {
        const tracked_ap_t *tracked = &state->aps[i];
        if (!tracked->seen_in_current_scan) {
            continue;
        }

        add_ap_to_channel_stats(stats, tracked);
    }

    printf("\nChannel analysis\n");
    printf("%-3s %3s %10s %5s %12s %10s %s\n",
           "CH",
           "APs",
           "Strongest",
           "Wide",
           "Interf.",
           "Stability",
           "Rating");

    for (uint8_t i = 0; i < OBSERVATORY_MAX_2G_CHANNEL; i++) {
        uint8_t interference = interference_percent(stats[i].interference_units);
        uint8_t stability = channel_stability_percent(&stats[i]);

        if (stats[i].strongest_rssi == -128) {
            printf("%-3u %3u %10s %5u %11u%% %9u%% %s\n",
                   (unsigned)stats[i].channel,
                   (unsigned)stats[i].ap_count,
                   "-",
                   (unsigned)stats[i].wide_channel_count,
                   (unsigned)interference,
                   (unsigned)stability,
                   channel_rating(interference, stability));
        } else {
            printf("%-3u %3u %7d dBm %5u %11u%% %9u%% %s\n",
                   (unsigned)stats[i].channel,
                   (unsigned)stats[i].ap_count,
                   stats[i].strongest_rssi,
                   (unsigned)stats[i].wide_channel_count,
                   (unsigned)interference,
                   (unsigned)stability,
                   channel_rating(interference, stability));
        }
    }

    printf("\nRecommended channel: %u\n", (unsigned)recommended_channel(stats));
}
