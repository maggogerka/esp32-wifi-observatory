#include "web_server_internal.h"

#include <ctype.h>
#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "network_analyzer.h"
#include "observatory_state.h"
#include "wifi_scanner.h"

#define API_BODY_LIMIT 512
#define API_QUERY_LIMIT 160
#define API_ADMIN_TOKEN_LIMIT 65

static observatory_snapshot_t s_snapshot_copy;

static esp_err_t send_chunkf(httpd_req_t *req, const char *format, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (written < 0 || written >= (int)sizeof(buffer)) {
        return ESP_ERR_INVALID_SIZE;
    }

    return httpd_resp_sendstr_chunk(req, buffer);
}

static void json_escape(const char *input, char *output, size_t output_size)
{
    if (output_size == 0) {
        return;
    }

    size_t out = 0;
    for (size_t in = 0; input != NULL && input[in] != '\0' && out + 1 < output_size; in++) {
        char c = input[in];
        const char *escaped = NULL;
        switch (c) {
        case '"':
            escaped = "\\\"";
            break;
        case '\\':
            escaped = "\\\\";
            break;
        case '\n':
            escaped = "\\n";
            break;
        case '\r':
            escaped = "\\r";
            break;
        case '\t':
            escaped = "\\t";
            break;
        default:
            break;
        }

        if (escaped != NULL) {
            size_t len = strlen(escaped);
            if (out + len >= output_size) {
                break;
            }
            memcpy(output + out, escaped, len);
            out += len;
        } else if ((unsigned char)c >= 0x20) {
            output[out++] = c;
        }
    }

    output[out] = '\0';
}

static esp_err_t begin_json(httpd_req_t *req, const char *status)
{
    if (status != NULL) {
        httpd_resp_set_status(req, status);
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    return ESP_OK;
}

static esp_err_t end_json(httpd_req_t *req)
{
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *code, const char *message)
{
    char escaped_message[192];
    json_escape(message, escaped_message, sizeof(escaped_message));
    begin_json(req, status);
    send_chunkf(req,
                "{\"error\":{\"code\":\"%s\",\"message\":\"%s\"}}",
                code,
                escaped_message);
    return end_json(req);
}

static bool request_has_admin_auth(httpd_req_t *req)
{
    char token[API_ADMIN_TOKEN_LIMIT];
    if (httpd_req_get_hdr_value_str(req, "X-Observatory-Admin", token, sizeof(token)) != ESP_OK) {
        return false;
    }

    return wifi_scanner_admin_token_matches(token);
}

static bool copy_snapshot(void)
{
    return observatory_state_copy_snapshot(&s_snapshot_copy);
}

static esp_err_t read_request_body(httpd_req_t *req, char *body, size_t body_size)
{
    if (req->content_len >= body_size || req->content_len > API_BODY_LIMIT) {
        return ESP_ERR_INVALID_SIZE;
    }

    size_t received = 0;
    while (received < req->content_len) {
        int ret = httpd_req_recv(req, body + received, req->content_len - received);
        if (ret <= 0) {
            return ESP_FAIL;
        }
        received += (size_t)ret;
    }
    body[received] = '\0';

    return ESP_OK;
}

static const char *skip_ws(const char *cursor)
{
    while (*cursor != '\0' && isspace((unsigned char)*cursor)) {
        cursor++;
    }

    return cursor;
}

static bool consume_char(const char **cursor, char expected)
{
    const char *pos = skip_ws(*cursor);
    if (*pos != expected) {
        return false;
    }

    *cursor = pos + 1;
    return true;
}

static bool parse_json_string_token(const char **cursor, char *out, size_t out_size)
{
    const char *pos = skip_ws(*cursor);
    if (*pos != '"' || out_size == 0) {
        return false;
    }
    pos++;

    size_t written = 0;
    while (*pos != '\0' && *pos != '"') {
        unsigned char c = (unsigned char)*pos++;
        if (c < 0x20) {
            return false;
        }
        if (c == '\\') {
            char escaped = *pos++;
            switch (escaped) {
            case '"':
            case '\\':
            case '/':
                c = (unsigned char)escaped;
                break;
            case 'b':
                c = '\b';
                break;
            case 'f':
                c = '\f';
                break;
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            default:
                return false;
            }
        }
        if (written + 1 >= out_size) {
            return false;
        }
        out[written++] = (char)c;
    }

    if (*pos != '"') {
        return false;
    }

    out[written] = '\0';
    *cursor = pos + 1;
    return true;
}

static bool parse_json_uint32_token(const char **cursor, uint32_t *out)
{
    const char *pos = skip_ws(*cursor);
    if (!isdigit((unsigned char)*pos)) {
        return false;
    }
    if (*pos == '0' && isdigit((unsigned char)pos[1])) {
        return false;
    }

    uint32_t value = 0;
    while (isdigit((unsigned char)*pos)) {
        uint32_t digit = (uint32_t)(*pos - '0');
        if (value > (UINT32_MAX - digit) / 10U) {
            return false;
        }
        value = (value * 10U) + digit;
        pos++;
    }

    *out = value;
    *cursor = pos;
    return true;
}

static bool parse_json_bool_token(const char **cursor, bool *out)
{
    const char *pos = skip_ws(*cursor);
    if (strncmp(pos, "true", 4) == 0) {
        *out = true;
        *cursor = pos + 4;
        return true;
    }
    if (strncmp(pos, "false", 5) == 0) {
        *out = false;
        *cursor = pos + 5;
        return true;
    }

    return false;
}

static bool parse_config_json(const char *body, observatory_runtime_config_t *config)
{
    const char *cursor = body;
    bool saw_field = false;

    if (!consume_char(&cursor, '{')) {
        return false;
    }

    cursor = skip_ws(cursor);
    if (*cursor == '}') {
        cursor++;
        return *skip_ws(cursor) == '\0';
    }

    while (true) {
        char key[32];
        if (!parse_json_string_token(&cursor, key, sizeof(key)) ||
            !consume_char(&cursor, ':')) {
            return false;
        }

        if (strcmp(key, "scan_interval_ms") == 0) {
            uint32_t value = 0;
            if (!parse_json_uint32_token(&cursor, &value)) {
                return false;
            }
            config->scan_interval_ms = value;
        } else if (strcmp(key, "max_records") == 0) {
            uint32_t value = 0;
            if (!parse_json_uint32_token(&cursor, &value) || value > UINT16_MAX) {
                return false;
            }
            config->max_records = (uint16_t)value;
        } else if (strcmp(key, "auto_scan_enabled") == 0) {
            if (!parse_json_bool_token(&cursor, &config->auto_scan_enabled)) {
                return false;
            }
        } else if (strcmp(key, "show_hidden") == 0) {
            if (!parse_json_bool_token(&cursor, &config->show_hidden)) {
                return false;
            }
        } else if (strcmp(key, "scan_mode") == 0) {
            char scan_mode[12];
            if (!parse_json_string_token(&cursor, scan_mode, sizeof(scan_mode))) {
                return false;
            }
            if (strcmp(scan_mode, "active") == 0) {
                config->active_scan = true;
            } else if (strcmp(scan_mode, "passive") == 0) {
                config->active_scan = false;
            } else {
                return false;
            }
        } else {
            return false;
        }

        saw_field = true;
        cursor = skip_ws(cursor);
        if (*cursor == ',') {
            cursor++;
            continue;
        }
        if (*cursor == '}') {
            cursor++;
            return saw_field && *skip_ws(cursor) == '\0';
        }

        return false;
    }
}

static void url_decode(char *text)
{
    char *read = text;
    char *write = text;

    while (*read != '\0') {
        if (*read == '%' && read[1] != '\0' && read[2] != '\0') {
            char hex[3] = {read[1], read[2], '\0'};
            char *end = NULL;
            long value = strtol(hex, &end, 16);
            if (end != NULL && *end == '\0') {
                *write++ = (char)value;
                read += 3;
                continue;
            }
        }

        *write++ = (*read == '+') ? ' ' : *read;
        read++;
    }

    *write = '\0';
}

static esp_err_t send_phy_array(httpd_req_t *req, const observed_ap_t *ap)
{
    bool first = true;
    send_chunkf(req, "[");
#define ADD_PHY(name, enabled) do { \
        if (enabled) { \
            send_chunkf(req, "%s\"%s\"", first ? "" : ",", name); \
            first = false; \
        } \
    } while (0)
    ADD_PHY("11b", ap->supports_11b);
    ADD_PHY("11g", ap->supports_11g);
    ADD_PHY("11n", ap->supports_11n);
    ADD_PHY("11ax", ap->supports_11ax);
#undef ADD_PHY
    return send_chunkf(req, "]");
}

static esp_err_t send_ap_object(httpd_req_t *req, const observed_ap_t *ap)
{
    char ssid[80];
    char bssid[18];
    json_escape(network_analyzer_display_ssid(ap), ssid, sizeof(ssid));
    network_analyzer_bssid_to_string(ap->bssid, bssid, sizeof(bssid));

    send_chunkf(req,
                "{\"ssid\":\"%s\",\"bssid\":\"%s\",\"rssi\":%d,\"channel\":%u,"
                "\"secondary_channel\":\"%s\",\"width\":\"%s\",\"auth\":\"%s\",\"phy\":",
                ssid,
                bssid,
                ap->rssi,
                (unsigned)ap->primary_channel,
                network_analyzer_secondary_channel_api_name(ap->secondary_channel),
                network_analyzer_secondary_channel_label(ap->secondary_channel),
                network_analyzer_auth_mode_name(ap->auth_mode));
    send_phy_array(req, ap);
    return send_chunkf(req,
                       ",\"wps\":%s,\"first_seen_ms\":%" PRIu32 ",\"last_seen_ms\":%" PRIu32
                       ",\"seen_count\":%" PRIu32 "}",
                       ap->supports_wps ? "true" : "false",
                       ap->first_seen_ms,
                       ap->last_seen_ms,
                       ap->seen_count);
}

static esp_err_t system_handler(httpd_req_t *req)
{
    if (!copy_snapshot()) {
        return send_error(req, "500 Internal Server Error", "state_unavailable", "State store is not initialized");
    }

    char device_name[OBSERVATORY_DEVICE_NAME_LEN * 2];
    json_escape(s_snapshot_copy.device_name, device_name, sizeof(device_name));
    const char *scanner_state = "idle";
    if (s_snapshot_copy.scan_in_progress || wifi_scanner_is_busy()) {
        scanner_state = "scanning";
    } else if (wifi_scanner_is_scan_queued()) {
        scanner_state = "queued";
    }

    begin_json(req, NULL);
    send_chunkf(req,
                "{\"device\":{\"name\":\"%s\",\"chip\":\"ESP32-S3\",\"firmware\":\"%s\",\"idf\":\"%s\"},",
                device_name,
                OBSERVATORY_FIRMWARE_VERSION,
                esp_get_idf_version());
    send_chunkf(req,
                "\"runtime\":{\"uptime_ms\":%" PRIu32 ",\"free_heap\":%" PRIu32
                ",\"minimum_free_heap\":%" PRIu32 ",\"free_psram\":%u},",
                (uint32_t)(esp_timer_get_time() / 1000ULL),
                esp_get_free_heap_size(),
                esp_get_minimum_free_heap_size(),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    send_chunkf(req,
                "\"scanner\":{\"state\":\"%s\",\"queued\":%s,\"interval_ms\":%" PRIu32
                ",\"auto_scan_enabled\":%s,\"last_scan_id\":%" PRIu32
                ",\"last_scan_duration_ms\":%" PRIu32 ",\"last_error\":%d},"
                "\"security\":{\"default_ap_password\":%s}}",
                scanner_state,
                wifi_scanner_is_scan_queued() ? "true" : "false",
                s_snapshot_copy.config.scan_interval_ms,
                s_snapshot_copy.config.auto_scan_enabled ? "true" : "false",
                s_snapshot_copy.scan_id,
                s_snapshot_copy.scan_duration_ms,
                s_snapshot_copy.last_error,
                wifi_scanner_uses_default_password() ? "true" : "false");
    return end_json(req);
}

static esp_err_t latest_scan_handler(httpd_req_t *req)
{
    if (!copy_snapshot()) {
        return send_error(req, "500 Internal Server Error", "state_unavailable", "State store is not initialized");
    }

    begin_json(req, NULL);
    send_chunkf(req,
                "{\"scan_id\":%" PRIu32 ",\"timestamp_ms\":%" PRIu32
                ",\"duration_ms\":%" PRIu32 ",\"scan_in_progress\":%s,\"data_valid\":%s,"
                "\"total_found\":%" PRIu16 ",\"returned\":%" PRIu16 ",\"truncated\":%s,"
                "\"access_points\":[",
                s_snapshot_copy.scan_id,
                s_snapshot_copy.scan_completed_ms,
                s_snapshot_copy.scan_duration_ms,
                s_snapshot_copy.scan_in_progress ? "true" : "false",
                s_snapshot_copy.data_valid ? "true" : "false",
                s_snapshot_copy.total_found,
                s_snapshot_copy.ap_count,
                s_snapshot_copy.results_truncated ? "true" : "false");

    for (uint16_t i = 0; i < s_snapshot_copy.ap_count; i++) {
        if (i > 0) {
            send_chunkf(req, ",");
        }
        send_ap_object(req, &s_snapshot_copy.access_points[i]);
    }

    send_chunkf(req, "]}");
    return end_json(req);
}

static esp_err_t channels_handler(httpd_req_t *req)
{
    if (!copy_snapshot()) {
        return send_error(req, "500 Internal Server Error", "state_unavailable", "State store is not initialized");
    }

    begin_json(req, NULL);
    send_chunkf(req,
                "{\"recommended_channel\":%u,\"method\":\"observed_ap_interference_score\","
                "\"note\":\"Experimental recommendation based on observed access points. "
                "Validate against router region and real throughput measurements. "
                "Observed interference score is inferred from scan results, not measured channel utilization.\","
                "\"channels\":[",
                (unsigned)s_snapshot_copy.recommended_channel);

    for (uint8_t i = 0; i < OBSERVATORY_CHANNEL_COUNT; i++) {
        const channel_analysis_t *channel = &s_snapshot_copy.channels[i];
        char strongest[16];
        if (channel->strongest_rssi == -128) {
            snprintf(strongest, sizeof(strongest), "null");
        } else {
            snprintf(strongest, sizeof(strongest), "%d", channel->strongest_rssi);
        }

        send_chunkf(req,
                    "%s{\"channel\":%u,\"ap_count\":%u,\"strongest_rssi\":%s,"
                    "\"wide_channel_count\":%u,\"observed_interference\":%u,"
                    "\"stability\":%u,\"score\":%u,\"rating\":\"%s\"}",
                    i == 0 ? "" : ",",
                    (unsigned)channel->channel,
                    (unsigned)channel->ap_count,
                    strongest,
                    (unsigned)channel->wide_channel_count,
                    (unsigned)channel->observed_interference,
                    (unsigned)channel->stability,
                    (unsigned)channel->score,
                    channel->rating);
    }

    send_chunkf(req, "]}");
    return end_json(req);
}

static esp_err_t history_handler(httpd_req_t *req)
{
    if (!copy_snapshot()) {
        return send_error(req, "500 Internal Server Error", "state_unavailable", "State store is not initialized");
    }

    char query[API_QUERY_LIMIT] = {0};
    char bssid_text[24] = {0};
    char limit_text[8] = {0};

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "bssid", bssid_text, sizeof(bssid_text)) != ESP_OK) {
        return send_error(req, "400 Bad Request", "missing_bssid", "Query parameter bssid is required");
    }

    url_decode(bssid_text);

    uint8_t bssid[6];
    if (!network_analyzer_parse_bssid(bssid_text, bssid)) {
        return send_error(req, "400 Bad Request", "invalid_bssid", "BSSID must use AA:BB:CC:DD:EE:FF format");
    }

    uint8_t limit = OBSERVATORY_RSSI_HISTORY_SIZE;
    if (httpd_query_key_value(query, "limit", limit_text, sizeof(limit_text)) == ESP_OK) {
        int parsed = atoi(limit_text);
        if (parsed > 0 && parsed < OBSERVATORY_RSSI_HISTORY_SIZE) {
            limit = (uint8_t)parsed;
        }
    }

    const tracked_ap_t *tracked = NULL;
    for (uint16_t i = 0; i < s_snapshot_copy.tracked_count; i++) {
        if (network_analyzer_bssid_equal(s_snapshot_copy.tracked_aps[i].ap.bssid, bssid)) {
            tracked = &s_snapshot_copy.tracked_aps[i];
            break;
        }
    }

    if (tracked == NULL) {
        return send_error(req, "404 Not Found", "bssid_not_found", "BSSID is not in the current history");
    }

    char ssid[80];
    json_escape(network_analyzer_display_ssid(&tracked->ap), ssid, sizeof(ssid));

    int8_t average = tracked->ap.rssi;
    int8_t min_rssi = tracked->ap.rssi;
    int8_t max_rssi = tracked->ap.rssi;
    (void)rssi_history_average(&tracked->rssi_history, &average);
    (void)rssi_history_min_max(&tracked->rssi_history, &min_rssi, &max_rssi);

    begin_json(req, NULL);
    send_chunkf(req,
                "{\"bssid\":\"%s\",\"ssid\":\"%s\",\"average_rssi\":%d,\"min_rssi\":%d,"
                "\"max_rssi\":%d,\"stability\":%u,\"samples\":[",
                bssid_text,
                ssid,
                average,
                min_rssi,
                max_rssi,
                (unsigned)rssi_history_stability_percent(&tracked->rssi_history));

    const rssi_history_t *history = &tracked->rssi_history;
    uint8_t sample_count = history->sample_count;
    uint8_t oldest_index = sample_count == OBSERVATORY_RSSI_HISTORY_SIZE ? history->write_index : 0;
    uint8_t start_offset = sample_count > limit ? (uint8_t)(sample_count - limit) : 0;
    bool first = true;

    for (uint8_t offset = start_offset; offset < sample_count; offset++) {
        uint8_t index = (uint8_t)((oldest_index + offset) % OBSERVATORY_RSSI_HISTORY_SIZE);
        send_chunkf(req,
                    "%s{\"timestamp_ms\":%" PRIu32 ",\"rssi\":%d}",
                    first ? "" : ",",
                    history->samples[index].timestamp_ms,
                    history->samples[index].rssi);
        first = false;
    }

    send_chunkf(req, "]}");
    return end_json(req);
}

static esp_err_t events_handler(httpd_req_t *req)
{
    if (!copy_snapshot()) {
        return send_error(req, "500 Internal Server Error", "state_unavailable", "State store is not initialized");
    }

    begin_json(req, NULL);
    send_chunkf(req, "{\"events\":[");
    for (uint16_t i = 0; i < s_snapshot_copy.event_count; i++) {
        const observatory_event_t *event = &s_snapshot_copy.events[i];
        char type[OBSERVATORY_EVENT_TYPE_LEN * 2];
        char severity[OBSERVATORY_EVENT_SEVERITY_LEN * 2];
        char bssid[40];
        char ssid[80];
        char message[OBSERVATORY_EVENT_MESSAGE_LEN * 2];
        json_escape(event->type, type, sizeof(type));
        json_escape(event->severity, severity, sizeof(severity));
        json_escape(event->bssid, bssid, sizeof(bssid));
        json_escape(event->ssid, ssid, sizeof(ssid));
        json_escape(event->message, message, sizeof(message));

        send_chunkf(req,
                    "%s{\"id\":%" PRIu32 ",\"timestamp_ms\":%" PRIu32
                    ",\"type\":\"%s\",\"severity\":\"%s\",\"bssid\":\"%s\","
                    "\"ssid\":\"%s\",\"message\":\"%s\"}",
                    i == 0 ? "" : ",",
                    event->id,
                    event->timestamp_ms,
                    type,
                    severity,
                    bssid,
                    ssid,
                    message);
    }
    send_chunkf(req, "]}");
    return end_json(req);
}

static esp_err_t post_scan_handler(httpd_req_t *req)
{
    if (wifi_scanner_is_busy() || wifi_scanner_is_scan_queued() || observatory_state_is_scan_in_progress()) {
        return send_error(req,
                          "409 Conflict",
                          "scan_busy",
                          "A Wi-Fi scan is already running");
    }

    esp_err_t err = wifi_scanner_request_scan();
    if (err != ESP_OK) {
        return send_error(req,
                          "409 Conflict",
                          "scan_busy",
                          "A Wi-Fi scan could not be queued");
    }

    begin_json(req, NULL);
    send_chunkf(req, "{\"requested\":true,\"state\":\"queued\"}");
    return end_json(req);
}

static esp_err_t get_config_handler(httpd_req_t *req)
{
    observatory_runtime_config_t config = observatory_state_get_config();
    begin_json(req, NULL);
    send_chunkf(req,
                "{\"scan_interval_ms\":%" PRIu32 ",\"auto_scan_enabled\":%s,"
                "\"scan_mode\":\"%s\",\"show_hidden\":%s,\"max_records\":%" PRIu16 "}",
                config.scan_interval_ms,
                config.auto_scan_enabled ? "true" : "false",
                config.active_scan ? "active" : "passive",
                config.show_hidden ? "true" : "false",
                config.max_records);
    return end_json(req);
}

static esp_err_t put_config_handler(httpd_req_t *req)
{
    if (!request_has_admin_auth(req)) {
        return send_error(req,
                          "401 Unauthorized",
                          "admin_auth_required",
                          "Settings changes require the AP password");
    }

    char body[API_BODY_LIMIT + 1];
    esp_err_t err = read_request_body(req, body, sizeof(body));
    if (err != ESP_OK) {
        return send_error(req, "400 Bad Request", "invalid_body", "Invalid or oversized JSON body");
    }

    observatory_runtime_config_t config = observatory_state_get_config();

    if (!parse_config_json(body, &config)) {
        return send_error(req,
                          "400 Bad Request",
                          "invalid_json",
                          "Configuration JSON is invalid or contains unsupported fields");
    }

    err = observatory_state_update_config(&config);
    if (err != ESP_OK) {
        return send_error(req,
                          "400 Bad Request",
                          "invalid_config",
                          "Configuration values are outside allowed limits");
    }

    (void)wifi_scanner_notify_config_changed();
    return get_config_handler(req);
}

esp_err_t web_server_register_api_handlers(httpd_handle_t server)
{
    const httpd_uri_t system_uri = {
        .uri = "/api/v1/system",
        .method = HTTP_GET,
        .handler = system_handler,
    };
    const httpd_uri_t latest_scan_uri = {
        .uri = "/api/v1/scan/latest",
        .method = HTTP_GET,
        .handler = latest_scan_handler,
    };
    const httpd_uri_t channels_uri = {
        .uri = "/api/v1/channels",
        .method = HTTP_GET,
        .handler = channels_handler,
    };
    const httpd_uri_t history_uri = {
        .uri = "/api/v1/history",
        .method = HTTP_GET,
        .handler = history_handler,
    };
    const httpd_uri_t events_uri = {
        .uri = "/api/v1/events",
        .method = HTTP_GET,
        .handler = events_handler,
    };
    const httpd_uri_t post_scan_uri = {
        .uri = "/api/v1/scan",
        .method = HTTP_POST,
        .handler = post_scan_handler,
    };
    const httpd_uri_t get_config_uri = {
        .uri = "/api/v1/config",
        .method = HTTP_GET,
        .handler = get_config_handler,
    };
    const httpd_uri_t put_config_uri = {
        .uri = "/api/v1/config",
        .method = HTTP_PUT,
        .handler = put_config_handler,
    };

    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &system_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &latest_scan_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &channels_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &history_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &events_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &post_scan_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &get_config_uri));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &put_config_uri));

    return ESP_OK;
}
