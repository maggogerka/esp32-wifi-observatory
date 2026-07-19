#include "web_server_internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"

#define OBSERVATORY_MAX_WS_CLIENTS 4

static const char *TAG = "websocket";
static httpd_handle_t s_server;
static int s_clients[OBSERVATORY_MAX_WS_CLIENTS] = {-1, -1, -1, -1};
static uint32_t s_last_scan_id;

static void add_client(int fd)
{
    for (uint8_t i = 0; i < OBSERVATORY_MAX_WS_CLIENTS; i++) {
        if (s_clients[i] == fd) {
            return;
        }
    }

    for (uint8_t i = 0; i < OBSERVATORY_MAX_WS_CLIENTS; i++) {
        if (s_clients[i] < 0) {
            s_clients[i] = fd;
            ESP_LOGI(TAG, "WebSocket client connected: fd=%d", fd);
            return;
        }
    }

    ESP_LOGW(TAG, "WebSocket client limit reached; fd=%d not tracked", fd);
}

static void remove_client(int fd)
{
    for (uint8_t i = 0; i < OBSERVATORY_MAX_WS_CLIENTS; i++) {
        if (s_clients[i] == fd) {
            s_clients[i] = -1;
            ESP_LOGI(TAG, "WebSocket client removed: fd=%d", fd);
            return;
        }
    }
}

static void broadcast_work(void *arg)
{
    (void)arg;

    if (s_server == NULL) {
        return;
    }

    char payload[80];
    int written = snprintf(payload,
                           sizeof(payload),
                           "{\"type\":\"scan_complete\",\"scan_id\":%" PRIu32 "}",
                           s_last_scan_id);
    if (written <= 0) {
        return;
    }

    httpd_ws_frame_t frame = {
        .type = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)payload,
        .len = (size_t)written,
    };

    for (uint8_t i = 0; i < OBSERVATORY_MAX_WS_CLIENTS; i++) {
        int fd = s_clients[i];
        if (fd < 0) {
            continue;
        }

        if (httpd_ws_get_fd_info(s_server, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            remove_client(fd);
            continue;
        }

        if (httpd_ws_send_frame_async(s_server, fd, &frame) != ESP_OK) {
            remove_client(fd);
        }
    }
}

static esp_err_t websocket_handler(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    if (req->method == HTTP_GET) {
        add_client(fd);
        return ESP_OK;
    }

    httpd_ws_frame_t frame = {0};
    esp_err_t err = httpd_ws_recv_frame(req, &frame, 0);
    if (err != ESP_OK) {
        remove_client(fd);
        return err;
    }

    if (frame.type == HTTPD_WS_TYPE_CLOSE) {
        remove_client(fd);
    }

    return ESP_OK;
}

esp_err_t web_server_register_websocket(httpd_handle_t server)
{
    s_server = server;

    const httpd_uri_t ws_uri = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = websocket_handler,
        .is_websocket = true,
    };

    return httpd_register_uri_handler(server, &ws_uri);
}

void web_server_websocket_notify(uint32_t scan_id)
{
    if (s_server == NULL) {
        return;
    }

    s_last_scan_id = scan_id;
    if (httpd_queue_work(s_server, broadcast_work, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "Failed to queue WebSocket update");
    }
}
