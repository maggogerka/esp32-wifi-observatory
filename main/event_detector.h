#ifndef EVENT_DETECTOR_H
#define EVENT_DETECTOR_H

#include <stdint.h>

#include "observatory_types.h"

void observatory_state_init(observatory_state_t *state);
void observatory_state_update(observatory_state_t *state,
                              const observed_ap_t *current_aps,
                              uint16_t current_count);
const tracked_ap_t *observatory_find_tracked_ap(const observatory_state_t *state, const uint8_t bssid[6]);
void observatory_print_current_aps(const observatory_state_t *state);

#endif
