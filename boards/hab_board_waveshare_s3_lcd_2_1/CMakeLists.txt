# Compiled only when this board is chosen (HAB_BOARD_WAVESHARE_S3_LCD_2_1).
set(srcs "")
if(CONFIG_HAB_BOARD_WAVESHARE_S3_LCD_2_1)
    set(srcs "board.c" "st7701.c")
endif()
idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES hab_board hab_board_rgb esp_driver_i2c esp_driver_spi esp_driver_ledc esp_driver_gpio
                  esp_lcd log freertos
)
