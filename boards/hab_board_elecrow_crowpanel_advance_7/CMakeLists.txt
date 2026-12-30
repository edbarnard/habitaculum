# Compiled only when this board is chosen (HAB_BOARD_ELECROW_CROWPANEL_ADVANCE_7).
set(srcs "")
if(CONFIG_HAB_BOARD_ELECROW_CROWPANEL_ADVANCE_7)
    set(srcs "board.c")
endif()
idf_component_register(
    SRCS ${srcs}
    PRIV_REQUIRES hab_board hab_board_rgb esp_driver_i2c esp_driver_gpio esp_lcd log freertos
)
