#include "wifi_scanner.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "network_analyzer.h"
#include "observatory_state.h"
#include "sdkconfig.h"

#define WIFI_SCANNER_QUEUE_LENGTH 1
#define WIFI_SCANNER_TASK_STACK 8192
#define WIFI_SCANNER_SCAN_TIMEOUT_MS 15000
#define WIFI_SCANNER_FALLBACK_PASSWORD "observatory1234"
#define WIFI_SCANNER_STOP_WAIT_MS 1000

static const char *TAG = "wifi_scanner";

typedef enum {
    WIFI_SCANNER_COMMAND_SCAN = 1,
    WIFI_SCANNER_COMMAND_CONFIG_CHANGED = 2,
} wifi_scanner_command_t;

static QueueHandle_t s_scan_queue;
static TaskHandle_t s_scan_task;
static portMUX_TYPE s_scan_state_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_scan_busy;
static volatile bool s_scan_queued;
static char s_device_name[OBSERVATORY_DEVICE_NAME_LEN];
static wifi_scanner_update_callback_t s_update_callback;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static void wifi_event_handler(void *arg,
                               esp_event_base_t event_base,
                               int32_t event_id,
                               void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_data;

    if (event_id == WIFI_EVENT_SCAN_DONE && s_scan_task != NULL) {
        xTaskNotifyGive(s_scan_task);
    }
}

static void build_device_name(void)
{
    uint8_t mac[6] = {0};
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    snprintf(s_device_name,
             sizeof(s_device_name),
             "WiFi-Observatory-%02X%02X",
             mac[4],
             mac[5]);
}

static const char *configured_ap_password(void)
{
    const char *password = CONFIG_OBSERVATORY_AP_PASSWORD;
    if (strlen(password) < 8) {
        ESP_LOGW(TAG, "Configured AP password is too short; using fallback password");
        return WIFI_SCANNER_FALLBACK_PASSWORD;
    }

    return password;
}

static void drain_scan_notification(void)
{
    (void)xTaskNotifyStateClear(NULL);
    while (ulTaskNotifyTake(pdTRUE, 0) > 0) {
    }
}

static void set_scan_busy(bool busy)
{
    taskENTER_CRITICAL(&s_scan_state_lock);
    s_scan_busy = busy;
    taskEXIT_CRITICAL(&s_scan_state_lock);
}

static bool try_begin_scan(void)
{
    bool started = false;

    taskENTER_CRITICAL(&s_scan_state_lock);
    if (!s_scan_busy) {
        s_scan_busy = true;
        started = true;
    }
    taskEXIT_CRITICAL(&s_scan_state_lock);

    return started;
}

static void begin_queued_scan(void)
{
    taskENTER_CRITICAL(&s_scan_state_lock);
    s_scan_queued = false;
    s_scan_busy = true;
    taskEXIT_CRITICAL(&s_scan_state_lock);
}

static bool reserve_scan_command(void)
{
    bool reserved = false;

    taskENTER_CRITICAL(&s_scan_state_lock);
    if (!s_scan_busy && !s_scan_queued) {
        s_scan_queued = true;
        reserved = true;
    }
    taskEXIT_CRITICAL(&s_scan_state_lock);

    return reserved;
}

static void release_scan_command(void)
{
    taskENTER_CRITICAL(&s_scan_state_lock);
    s_scan_queued = false;
    taskEXIT_CRITICAL(&s_scan_state_lock);
}

static void cleanup_timed_out_scan(void)
{
    esp_err_t stop_err = esp_wifi_scan_stop();
    if (stop_err != ESP_OK && stop_err != ESP_ERR_WIFI_STATE) {
        ESP_LOGW(TAG, "Failed to stop timed-out scan: %s", esp_err_to_name(stop_err));
    }

    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(WIFI_SCANNER_STOP_WAIT_MS));
    drain_scan_notification();
    (void)esp_wifi_clear_ap_list();
}

static esp_err_t configure_wifi_apsta(void)
{
    build_device_name();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        WIFI_EVENT_SCAN_DONE,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    wifi_config_t ap_config = {0};
    snprintf((char *)ap_config.ap.ssid, sizeof(ap_config.ap.ssid), "%s", s_device_name);
    ap_config.ap.ssid_len = (uint8_t)strlen(s_device_name);
    snprintf((char *)ap_config.ap.password,
             sizeof(ap_config.ap.password),
             "%s",
             configured_ap_password());
    ap_config.ap.channel = CONFIG_OBSERVATORY_AP_CHANNEL;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap_config.ap.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Started AP %s at http://192.168.4.1", s_device_name);
    return ESP_OK;
}

static esp_err_t run_scan_once(void)
{
    if (!wifi_scanner_is_busy() && !try_begin_scan()) {
        return ESP_ERR_INVALID_STATE;
    }

    drain_scan_notification();

    observatory_runtime_config_t config = observatory_state_get_config();
    uint32_t scan_started_ms = now_ms();
    observatory_state_set_scan_started(scan_started_ms);

    wifi_scan_config_t scan_config = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = config.show_hidden,
        .scan_type = config.active_scan ? WIFI_SCAN_TYPE_ACTIVE : WIFI_SCAN_TYPE_PASSIVE,
    };

    ESP_LOGI(TAG, "Starting %s scan", config.active_scan ? "active" : "passive");
    esp_err_t err = esp_wifi_scan_start(&scan_config, false);
    if (err != ESP_OK) {
        observatory_state_record_scan_error(now_ms(), err, "Failed to start Wi-Fi scan");
        set_scan_busy(false);
        return err;
    }

    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(WIFI_SCANNER_SCAN_TIMEOUT_MS)) == 0) {
        cleanup_timed_out_scan();
        observatory_state_record_scan_error(now_ms(), ESP_ERR_TIMEOUT, "Wi-Fi scan timed out");
        set_scan_busy(false);
        return ESP_ERR_TIMEOUT;
    }

    uint16_t total_found = 0;
    err = esp_wifi_scan_get_ap_num(&total_found);
    if (err != ESP_OK) {
        observatory_state_record_scan_error(now_ms(), err, "Failed to read Wi-Fi scan count");
        (void)esp_wifi_clear_ap_list();
        set_scan_busy(false);
        return err;
    }

    uint16_t records_to_read = total_found;
    if (records_to_read > config.max_records) {
        records_to_read = config.max_records;
    }
    if (records_to_read > OBSERVATORY_MAX_APS) {
        records_to_read = OBSERVATORY_MAX_APS;
    }

    static wifi_ap_record_t records[OBSERVATORY_MAX_APS];
    static observed_ap_t observed_aps[OBSERVATORY_MAX_APS];
    memset(records, 0, sizeof(records));
    memset(observed_aps, 0, sizeof(observed_aps));

    err = esp_wifi_scan_get_ap_records(&records_to_read, records);
    if (err != ESP_OK) {
        observatory_state_record_scan_error(now_ms(), err, "Failed to read Wi-Fi scan records");
        (void)esp_wifi_clear_ap_list();
        set_scan_busy(false);
        return err;
    }
    (void)esp_wifi_clear_ap_list();

    uint32_t scan_finished_ms = now_ms();
    for (uint16_t i = 0; i < records_to_read; i++) {
        network_analyzer_observed_from_record(&records[i], scan_finished_ms, &observed_aps[i]);
    }

    bool truncated = total_found > records_to_read;
    observatory_state_publish_scan(observed_aps,
                                   total_found,
                                   records_to_read,
                                   truncated,
                                   scan_started_ms,
                                   scan_finished_ms - scan_started_ms);

    uint32_t completed_scan_id = observatory_state_next_scan_id_hint() - 1;
    ESP_LOGI(TAG,
             "Scan #%" PRIu32 " complete: found=%" PRIu16 " returned=%" PRIu16 "%s",
             completed_scan_id,
             total_found,
             records_to_read,
             truncated ? " truncated" : "");

    set_scan_busy(false);
    if (s_update_callback != NULL) {
        s_update_callback(completed_scan_id);
    }

    return ESP_OK;
}

static void scanner_task(void *arg)
{
    (void)arg;

    wifi_scanner_command_t command = WIFI_SCANNER_COMMAND_CONFIG_CHANGED;
    while (true) {
        observatory_runtime_config_t config = observatory_state_get_config();
        TickType_t wait_ticks = config.auto_scan_enabled ?
                                pdMS_TO_TICKS(config.scan_interval_ms) :
                                portMAX_DELAY;

        bool command_received = xQueueReceive(s_scan_queue, &command, wait_ticks) == pdTRUE;
        if (command_received && command == WIFI_SCANNER_COMMAND_SCAN) {
            begin_queued_scan();
            (void)run_scan_once();
            continue;
        }

        if (command_received && command == WIFI_SCANNER_COMMAND_CONFIG_CHANGED) {
            config = observatory_state_get_config();
            if (!config.auto_scan_enabled) {
                continue;
            }
        } else if (!config.auto_scan_enabled) {
            continue;
        }

        (void)run_scan_once();
    }
}

esp_err_t wifi_scanner_init(void)
{
    s_scan_queue = xQueueCreate(WIFI_SCANNER_QUEUE_LENGTH, sizeof(wifi_scanner_command_t));
    if (s_scan_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    return configure_wifi_apsta();
}

esp_err_t wifi_scanner_start(void)
{
    if (s_scan_task != NULL) {
        return ESP_OK;
    }

    BaseType_t ok = xTaskCreate(scanner_task,
                                "wifi_scanner",
                                WIFI_SCANNER_TASK_STACK,
                                NULL,
                                5,
                                &s_scan_task);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    return wifi_scanner_request_scan();
}

esp_err_t wifi_scanner_request_scan(void)
{
    if (s_scan_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (!reserve_scan_command()) {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_scanner_command_t command = WIFI_SCANNER_COMMAND_SCAN;
    if (xQueueOverwrite(s_scan_queue, &command) != pdPASS) {
        release_scan_command();
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

esp_err_t wifi_scanner_notify_config_changed(void)
{
    if (s_scan_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (wifi_scanner_is_scan_queued()) {
        return ESP_OK;
    }

    wifi_scanner_command_t command = WIFI_SCANNER_COMMAND_CONFIG_CHANGED;
    if (xQueueOverwrite(s_scan_queue, &command) != pdPASS) {
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

bool wifi_scanner_is_busy(void)
{
    taskENTER_CRITICAL(&s_scan_state_lock);
    bool busy = s_scan_busy;
    taskEXIT_CRITICAL(&s_scan_state_lock);

    return busy;
}

bool wifi_scanner_is_scan_queued(void)
{
    taskENTER_CRITICAL(&s_scan_state_lock);
    bool queued = s_scan_queued;
    taskEXIT_CRITICAL(&s_scan_state_lock);

    return queued;
}

bool wifi_scanner_uses_default_password(void)
{
    return strcmp(CONFIG_OBSERVATORY_AP_PASSWORD, WIFI_SCANNER_FALLBACK_PASSWORD) == 0;
}

bool wifi_scanner_admin_token_matches(const char *token)
{
    return token != NULL && strcmp(token, configured_ap_password()) == 0;
}

const char *wifi_scanner_device_name(void)
{
    return s_device_name;
}

void wifi_scanner_set_update_callback(wifi_scanner_update_callback_t callback)
{
    s_update_callback = callback;
}
