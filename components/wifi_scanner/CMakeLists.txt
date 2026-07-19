idf_component_register(SRCS "wifi_scanner.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_event esp_netif esp_timer esp_wifi freertos network_analyzer observatory_state)
