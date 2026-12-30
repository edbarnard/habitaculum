# Compiled only when this board is chosen (HAB_BOARD_M5STACK_STICKS3).
set(srcs "")
if(CONFIG_HAB_BOARD_M5STACK_STICKS3)
    set(srcs "board.c")
endif()
idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES hab_board hab_board_spi esp_driver_i2c esp_driver_ledc esp_driver_gpio esp_driver_spi lvgl
                  log freertos
)
