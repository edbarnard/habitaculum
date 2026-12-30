# The board API. Each board is its own component under boards/; the board chosen in
# menuconfig (HAB_BOARD) implements these functions. With HAB_BOARD_NONE, hab_board.c
# supplies a board with nothing on it.
idf_component_register(
    SRCS "hab_board.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES freertos log
)
