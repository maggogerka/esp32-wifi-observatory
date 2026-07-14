idf_component_register(SRCS "observatory_state.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_timer freertos network_analyzer)
