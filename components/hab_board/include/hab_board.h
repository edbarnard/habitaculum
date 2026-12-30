// One API for the board's hardware: what it has, the backlight, buttons, real-time clock and
// buzzer. No LVGL here, so screenless apps can use it; the screen is started through
// hab_board_display.h.
//
// The board is chosen in menuconfig (HAB_BOARD). Its component, under boards/, implements
// these functions. With HAB_BOARD_NONE they describe a board with nothing on it.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// hab_board_info_t.inputs
#define HAB_IN_TOUCH   (1u << 0)
#define HAB_IN_BUTTONS (1u << 1)

// hab_board_info_t.has
#define HAB_HAS_RTC     (1u << 0)
#define HAB_HAS_BATTERY (1u << 1)
#define HAB_HAS_BUZZER  (1u << 2)
#define HAB_HAS_LED     (1u << 3)

typedef struct {
    const char *id;     // "elecrow_crowpanel_advance_7": stable, checked by updates
    const char *name;   // for people
    uint16_t w, h;      // screen size in pixels; 0 with no screen
    bool round;
    uint32_t inputs;    // HAB_IN_*
    uint32_t has;       // HAB_HAS_*
    int setup_button;   // button held to open Wi-Fi setup (index for hab_board_button_*), or -1
} hab_board_info_t;

// Buses, IO expanders, helper chips and power: call first. The backlight starts off.
esp_err_t hab_board_init(void);
const hab_board_info_t *hab_board_info(void);

// 0 is off, 100 the brightest. Does nothing on boards without a backlight.
void hab_board_backlight_set(uint8_t percent);

int hab_board_button_count(void);
bool hab_board_button_pressed(int index);  // current state, true while held

// Real-time clock, in UTC. ESP_ERR_NOT_SUPPORTED without one (check HAB_HAS_RTC). Pass these
// to hab_time_init() on boards that have one.
esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid);
esp_err_t hab_board_rtc_write(const struct tm *utc);

void hab_board_buzzer(bool on);  // does nothing without HAB_HAS_BUZZER

// Call `cb` (from a small task of its own) once the board's setup button has been held for
// `hold_ms`; again only after it has been released. Does nothing if the board has no setup
// button. Typically: hab_board_watch_setup_button(5000, hab_wifi_setup_request).
typedef void (*hab_board_hold_cb_t)(void);
void hab_board_watch_setup_button(uint32_t hold_ms, hab_board_hold_cb_t cb);

#ifdef __cplusplus
}
#endif
