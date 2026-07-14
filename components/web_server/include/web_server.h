#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <stdint.h>

#include "esp_err.h"

esp_err_t web_server_start(void);
void web_server_notify_scan_update(uint32_t scan_id);

#endif
