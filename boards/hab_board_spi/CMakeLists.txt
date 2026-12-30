# Compiled only when the chosen board has a small SPI screen (HAB_BOARD_GROUP_SPI).
set(srcs "")
if(CONFIG_HAB_BOARD_GROUP_SPI)
    set(srcs "hab_board_spi.c")
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES hab_board esp_lcd
    PRIV_REQUIRES esp_lvgl_port lvgl esp_driver_spi log
)
