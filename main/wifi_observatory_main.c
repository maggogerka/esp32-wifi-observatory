#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#define MAX_AP_RECORDS 20
#define SCAN_INTERVAL_MS 10000

static const char *TAG = "wifi_observatory";

static const char *auth_mode_name(wifi_auth_mode_t auth_mode)
{
    switch (auth_mode) {
    case WIFI_AUTH_OPEN:
        return "OPEN";
    case WIFI_AUTH_OWE:
        return "OWE";
    case WIFI_AUTH_WEP:
        return "WEP";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    case WIFI_AUTH_WPA3_ENT_192:
        return "WPA3-ENT-192";
    case WIFI_AUTH_WPA3_ENTERPRISE:
        return "WPA3-ENT";
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
        return "WPA2/WPA3-ENT";
    case WIFI_AUTH_WPA_ENTERPRISE:
        return "WPA-ENT";
    case WIFI_AUTH_WAPI_PSK:
        return "WAPI";
    case WIFI_AUTH_DPP:
        return "DPP";
    default:
        return "UNKNOWN";
    }
}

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

static void print_scan_results(const wifi_ap_record_t *records, uint16_t record_count)
{
    printf("\nFound %" PRIu16 " Wi-Fi network(s)\n", record_count);
    printf("%-3s %-5s %-4s %-12s %s\n", "#", "RSSI", "CH", "AUTH", "SSID");

    for (uint16_t i = 0; i < record_count; i++) {
        char ssid[sizeof(records[i].ssid) + 1];
        memcpy(ssid, records[i].ssid, sizeof(records[i].ssid));
        ssid[sizeof(records[i].ssid)] = '\0';

        printf("%-3" PRIu16 " %-5d %-4u %-12s %s\n",
               (uint16_t)(i + 1),
               records[i].rssi,
               records[i].primary,
               auth_mode_name(records[i].authmode),
               ssid[0] ? ssid : "<hidden>");
    }
}

static void scan_wifi_once(void)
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

    uint16_t ap_count = 0;
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_num(&ap_count));

    uint16_t records_to_read = ap_count;
    if (records_to_read > MAX_AP_RECORDS) {
        records_to_read = MAX_AP_RECORDS;
    }

    wifi_ap_record_t records[MAX_AP_RECORDS] = {0};
    ESP_ERROR_CHECK(esp_wifi_scan_get_ap_records(&records_to_read, records));
    print_scan_results(records, records_to_read);

    if (ap_count > records_to_read) {
        printf("Showing first %" PRIu16 " of %" PRIu16 " network(s)\n",
               records_to_read,
               ap_count);
    }
}

void app_main(void)
{
    printf("\nESP32-S3 Wi-Fi Observatory starting...\n");

    init_nvs();
    init_wifi_station();

    while (true) {
        scan_wifi_once();
        vTaskDelay(pdMS_TO_TICKS(SCAN_INTERVAL_MS));
    }
}
