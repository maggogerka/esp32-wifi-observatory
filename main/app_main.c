#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "observatory_state.h"
#include "web_server.h"
#include "wifi_scanner.h"

static const char *TAG = "app_main";

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting ESP32-S3 Wi-Fi Observatory %s", OBSERVATORY_FIRMWARE_VERSION);

    init_nvs();

    ESP_ERROR_CHECK(wifi_scanner_init());
    ESP_ERROR_CHECK(observatory_state_init(wifi_scanner_device_name()));
    ESP_ERROR_CHECK(web_server_start());

    wifi_scanner_set_update_callback(web_server_notify_scan_update);
    ESP_ERROR_CHECK(wifi_scanner_start());

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(60000));
    }
}
