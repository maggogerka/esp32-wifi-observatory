#include <inttypes.h>
#include <stdio.h>

#include "channel_analysis.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "event_detector.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "observed_ap.h"
#include "observatory_types.h"

static const char *TAG = "wifi_observatory";

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void init_wifi_station(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static uint16_t scan_wifi(observed_ap_t *observed_aps, uint16_t observed_capacity)
{
    wifi_scan_config_t scan_config = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };

    ESP_LOGI(TAG, "Scanning Wi-Fi networks...");
    ESP_ERROR_CHECK(esp_wifi_scan_start(&scan_config, true));

    uint16_t found_count = 0;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&found_count));

    uint16_t records_to_read = found_count;
    if (records_to_read > observed_capacity) {
        records_to_read = observed_capacity;
    }

    static wifi_ap_record_t records[OBSERVATORY_MAX_APS];
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&records_to_read, records));

    uint32_t scan_time_ms = now_ms();
    for (uint16_t i = 0; i < records_to_read; i++) {
        observed_ap_from_record(&records[i], scan_time_ms, &observed_aps[i]);
    }

    if (found_count > records_to_read) {
        printf("Scan found %" PRIu16 " AP(s), tracking first %" PRIu16 ". Increase OBSERVATORY_MAX_APS if needed.\n",
               found_count,
               records_to_read);
    }

    return records_to_read;
}

void app_main(void)
{
    printf("\nESP32-S3 Wi-Fi Observatory %s starting...\n", OBSERVATORY_VERSION);

    init_nvs();
    init_wifi_station();

    static observatory_state_t state;
    observatory_state_init(&state);

    static observed_ap_t current_aps[OBSERVATORY_MAX_APS];

    while (true) {
        uint16_t current_count = scan_wifi(current_aps, OBSERVATORY_MAX_APS);

        printf("\nScan result: %" PRIu16 " AP(s)\n", current_count);
        observatory_state_update(&state, current_aps, current_count);
        observatory_print_current_aps(&state);
        channel_analysis_print(&state);

        vTaskDelay(pdMS_TO_TICKS(OBSERVATORY_SCAN_INTERVAL_MS));
    }
}
