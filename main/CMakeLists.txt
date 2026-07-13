idf_component_register(SRCS "wifi_observatory_main.c"
                       PRIV_REQUIRES esp_event esp_netif esp_wifi nvs_flash
                       INCLUDE_DIRS "")
