idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES hab_settings_store hab_wifi_setup hab_web_settings hab_updates hab_timekeeping
                  esp_driver_gpio esp_event
)
