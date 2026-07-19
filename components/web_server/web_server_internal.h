#ifndef WEB_SERVER_INTERNAL_H
#define WEB_SERVER_INTERNAL_H

#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t web_server_register_api_handlers(httpd_handle_t server);
esp_err_t web_server_register_websocket(httpd_handle_t server);
void web_server_websocket_notify(uint32_t scan_id);

#endif
