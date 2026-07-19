idf_component_register(SRCS "web_server.c"
                            "api_handlers.c"
                            "websocket.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "."
                           REQUIRES esp_http_server esp_timer network_analyzer observatory_state wifi_scanner
                       EMBED_TXTFILES
                            "../../frontend/index.html"
                            "../../frontend/styles.css"
                            "../../frontend/app.js"
                            "../../frontend/charts.js")
