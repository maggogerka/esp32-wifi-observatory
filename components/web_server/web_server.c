#include "web_server.h"

#include <stddef.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "web_server_internal.h"

static const char *TAG = "web_server";
static httpd_handle_t s_server;

extern const unsigned char index_html_start[] asm("_binary_index_html_start");
extern const unsigned char index_html_end[] asm("_binary_index_html_end");
extern const unsigned char styles_css_start[] asm("_binary_styles_css_start");
extern const unsigned char styles_css_end[] asm("_binary_styles_css_end");
extern const unsigned char app_js_start[] asm("_binary_app_js_start");
extern const unsigned char app_js_end[] asm("_binary_app_js_end");
extern const unsigned char charts_js_start[] asm("_binary_charts_js_start");
extern const unsigned char charts_js_end[] asm("_binary_charts_js_end");

static esp_err_t send_embedded_file(httpd_req_t *req,
                                    const unsigned char *start,
                                    const unsigned char *end,
                                    const char *content_type)
{
    size_t length = (size_t)(end - start);
    if (length > 0 && start[length - 1] == '\0') {
        length--;
    }

    httpd_resp_set_type(req, content_type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)start, length);
}

static esp_err_t index_handler(httpd_req_t *req)
{
    return send_embedded_file(req,
                              index_html_start,
                              index_html_end,
                              "text/html; charset=utf-8");
}

static esp_err_t styles_handler(httpd_req_t *req)
{
    return send_embedded_file(req,
                              styles_css_start,
                              styles_css_end,
                              "text/css; charset=utf-8");
}

static esp_err_t app_js_handler(httpd_req_t *req)
{
    return send_embedded_file(req,
                              app_js_start,
                              app_js_end,
                              "application/javascript; charset=utf-8");
}

static esp_err_t charts_js_handler(httpd_req_t *req)
{
    return send_embedded_file(req,
                              charts_js_start,
                              charts_js_end,
                              "application/javascript; charset=utf-8");
}

static esp_err_t register_static_handlers(httpd_handle_t server)
{
    const httpd_uri_t index_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_handler,
    };
    const httpd_uri_t styles_uri = {
        .uri = "/styles.css",
        .method = HTTP_GET,
        .handler = styles_handler,
    };
    const httpd_uri_t app_uri = {
        .uri = "/app.js",
        .method = HTTP_GET,
        .handler = app_js_handler,
    };
    const httpd_uri_t charts_uri = {
        .uri = "/charts.js",
        .method = HTTP_GET,
        .handler = charts_js_handler,
    };

    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &index_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &styles_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &app_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &charts_uri));

    return ESP_OK;
}

esp_err_t web_server_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 16;
    config.lru_purge_enable = true;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server: %s", esp_err_to_name(err));
        return err;
    }

    ESP_ERROR_CHECK(register_static_handlers(s_server));
    ESP_ERROR_CHECK(web_server_register_api_handlers(s_server));
    ESP_ERROR_CHECK(web_server_register_websocket(s_server));

    ESP_LOGI(TAG, "HTTP server started at http://192.168.4.1");
    return ESP_OK;
}

void web_server_notify_scan_update(uint32_t scan_id)
{
    if (s_server == NULL) {
        return;
    }

    web_server_websocket_notify(scan_id);
}
