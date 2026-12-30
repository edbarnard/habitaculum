// Shared code for boards with an RGB parallel screen on the ESP32-S3 (board group A). A board
// fills in hab_rgb_panel_t and calls hab_rgb_display_start() from its hab_board_display_start().
//
// The setup is the one Porthole runs on: LVGL draws straight into two frame buffers in PSRAM
// ("direct mode"), redrawing only what changed, and the buffers swap in step with the panel's
// refresh, so nothing tears. Bounce buffers in internal RAM feed the panel, so busy PSRAM
// (Wi-Fi, flash writes) doesn't make the picture drift.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "hab_board_display.h"

#ifdef __cplusplus
extern "C" {
#endif

// Reads the touch screen: true and the point while touched. Called from LVGL's task.
typedef bool (*hab_rgb_touch_read_t)(uint16_t *x, uint16_t *y);

typedef struct {
    uint16_t w, h;
    uint32_t pclk_hz;
    uint8_t hsync_pulse, hsync_back, hsync_front;
    uint8_t vsync_pulse, vsync_back, vsync_front;
    bool pclk_active_neg;  // data sampled on the clock's falling edge
    int de, vsync, hsync, pclk, disp;  // GPIOs; disp -1 if none
    int data[16];          // B0-B4, G0-G5, R0-R4
    uint16_t bounce_lines; // lines per bounce buffer; 0 for the default (20)
    hab_rgb_touch_read_t touch_read;  // NULL: no touch screen
} hab_rgb_panel_t;

// Builds the panel, starts LVGL and registers the touch screen. Any setup the panel needs
// first (a controller's init sequence over SPI, say) is the board's job, before this.
lv_display_t *hab_rgb_display_start(const hab_rgb_panel_t *p);

#ifdef __cplusplus
}
#endif
