# Compiled only when the chosen board is an RGB-panel board (HAB_BOARD_GROUP_RGB).
set(srcs "")
if(CONFIG_HAB_BOARD_GROUP_RGB)
    set(srcs "hab_board_rgb.c")
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES hab_board esp_lcd
    PRIV_REQUIRES esp_lvgl_port lvgl log
)
