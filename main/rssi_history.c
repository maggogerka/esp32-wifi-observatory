#include "rssi_history.h"

#include <stdlib.h>
#include <string.h>

void rssi_history_init(rssi_history_t *history)
{
    memset(history, 0, sizeof(*history));
}

void rssi_history_add(rssi_history_t *history, int8_t rssi)
{
    history->samples[history->write_index] = rssi;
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
        sum += history->samples[i];
    }

    *average = (int8_t)(sum / history->sample_count);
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
    int8_t previous = history->samples[oldest_index];

    for (uint8_t offset = 1; offset < history->sample_count; offset++) {
        uint8_t index = (uint8_t)((oldest_index + offset) % OBSERVATORY_RSSI_HISTORY_SIZE);
        int8_t current = history->samples[index];
        total_delta += (uint16_t)abs((int)current - (int)previous);
        previous = current;
    }

    uint16_t average_delta = total_delta / (history->sample_count - 1);
    if (average_delta >= 12) {
        return 0;
    }

    return (uint8_t)(100 - (average_delta * 8));
}
