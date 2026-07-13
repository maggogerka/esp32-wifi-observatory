#ifndef RSSI_HISTORY_H
#define RSSI_HISTORY_H

#include <stdbool.h>
#include <stdint.h>

#include "observatory_types.h"

void rssi_history_init(rssi_history_t *history);
void rssi_history_add(rssi_history_t *history, int8_t rssi);
bool rssi_history_average(const rssi_history_t *history, int8_t *average);
uint8_t rssi_history_stability_percent(const rssi_history_t *history);

#endif
