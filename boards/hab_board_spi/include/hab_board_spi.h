// Shared code for boards with a small SPI screen (board group C). A board fills in
// hab_spi_panel_t and calls hab_spi_display_start() from its hab_board_display_start().
//
// LVGL draws into two partial buffers in internal DMA memory (a band of lines each) and
// sends them to the panel over SPI while it draws the next. Boards without a touch screen
// get their buttons as LVGL keys, with a default group, so widgets can be focused and pressed.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "hab_board_display.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t w, h;          // the panel's own size, unrotated (e.g. 135x240)
    uint16_t mem_w, mem_h;  // the controller's memory (240x320 for an ST7789)
    int host;               // SPI2_HOST or SPI3_HOST
    int mosi, sclk, cs, dc, rst;  // GPIOs; rst -1 if none
    uint32_t pclk_hz;
    uint16_t gap_x, gap_y;  // where the visible area starts in the controller's memory, unrotated
    bool invert;            // the panel needs colour inversion
    bool bgr;               // blue first
    int rotation;           // the board's usual orientation: degrees clockwise from the panel's own
    uint16_t buf_lines;     // lines per draw buffer; 0 for the default (40)
    // Buttons as LVGL keys: keys[i] is the key for hab_board_button_pressed(i) (LV_KEY_ENTER,
    // LV_KEY_NEXT, ...), 0 for none. n_keys 0: no keypad.
    const uint32_t *keys;
    int n_keys;
} hab_spi_panel_t;

// Starts the SPI bus, the ST7789 panel and LVGL, and registers the buttons as a keypad.
// The panel must already have power (that's the board's job, before this).
lv_display_t *hab_spi_display_start(const hab_spi_panel_t *p);

#ifdef __cplusplus
}
#endif
