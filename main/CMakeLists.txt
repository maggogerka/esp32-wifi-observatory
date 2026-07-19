idf_component_register(SRCS "app_main.c"
                       PRIV_REQUIRES nvs_flash observatory_state web_server wifi_scanner
                       INCLUDE_DIRS ".")
