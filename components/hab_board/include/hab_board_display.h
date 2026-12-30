// Starting the board's screen with LVGL. Only boards with a screen implement this, and only
// apps that use LVGL include it (it needs nothing from LVGL to compile, but you'll want lvgl.h
// to do anything with the result).
#pragma once

#include <stdbool.h>
#include <stdint.h>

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

#ifdef __cplusplus
}
#endif
