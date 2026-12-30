idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES hab_board hab_settings_store hab_wifi_setup hab_web_settings hab_updates hab_timekeeping
                  esp_event esp_app_format lvgl
)
