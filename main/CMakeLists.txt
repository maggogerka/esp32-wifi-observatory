idf_component_register(SRCS "wifi_observatory_main.c"
                            "observed_ap.c"
                            "rssi_history.c"
                            "event_detector.c"
                            "channel_analysis.c"
                       PRIV_REQUIRES esp_event esp_netif esp_timer esp_wifi nvs_flash
                       INCLUDE_DIRS ".")
