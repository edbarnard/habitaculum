// Starting the board's screen with LVGL. Only boards with a screen implement this, and only
// apps that use LVGL include it (it needs nothing from LVGL to compile, but you'll want lvgl.h
// to do anything with the result).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _lv_display_t lv_display_t;

// Starts LVGL (its own task) and the screen, and registers the touch screen or buttons as
// LVGL input devices. The backlight stays as it was: turn it on with hab_board_backlight_set()
// once the first screen is drawn. Call after hab_board_init(), once.
lv_display_t *hab_board_display_start(void);

// LVGL isn't thread-safe: hold this lock around LVGL calls made outside LVGL's own task
// (event handlers, app_main). timeout_ms 0 waits for ever.
bool hab_board_display_lock(uint32_t timeout_ms);
void hab_board_display_unlock(void);

// Turns the picture by 0, 90, 180 or 270 degrees clockwise from the board's usual orientation
// (the one hab_board_info() gives the size for). LVGL's resolution follows, and so do touch
// points: lay out from lv_display_get_horizontal_resolution() / _vertical_resolution(), not
// from hab_board_info(). Small SPI screens turn in hardware, at no cost.
// ESP_ERR_NOT_SUPPORTED for anything but 0 on RGB-panel boards, which stream frame buffers
// straight to the screen and can't turn them cheaply. Takes the display lock itself.
esp_err_t hab_board_display_set_rotation(int degrees);

#ifdef __cplusplus
}
#endif
