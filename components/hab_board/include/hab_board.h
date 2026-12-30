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

// The battery, on boards with one (HAB_HAS_BATTERY); ESP_ERR_NOT_SUPPORTED otherwise.
typedef struct {
    uint16_t mv;          // battery voltage; reads high while charging
    uint8_t percent;      // rough charge estimate from the voltage (a LiPo cell's curve), 0-100
    bool external_power;  // running from USB or other outside power (charging if not full)
} hab_board_battery_t;
esp_err_t hab_board_battery_read(hab_board_battery_t *out);

// Opening Wi-Fi setup at the device: holding the board's setup button, or (on a touch board
// with the screen started) holding a finger still on the screen, for `hold_ms` (8000 is
// Habitaculum's usual). Either one counts. A finger that moves more than about 20 px starts
// the count again, so slow drags and scrolls don't open setup.
//
// `cb` runs once the hold is long enough, and again only after everything has been released.
// `hint`, if not NULL, is called once a hold has lasted 2 s with the whole seconds left, again
// each time that number changes, and with 0 when the hold ends (released, moved, done or
// paused) so the app can take its countdown down. Both run in a small task of the library's:
// take the display lock before drawing. Typically:
//     hab_board_watch_setup(8000, hab_wifi_setup_request, show_countdown);
typedef void (*hab_board_hold_cb_t)(void);
typedef void (*hab_board_hint_cb_t)(uint32_t seconds_left);
void hab_board_watch_setup(uint32_t hold_ms, hab_board_hold_cb_t cb, hab_board_hint_cb_t hint);

// Pause (false) or resume (true) the screen hold, for screens where holding a finger down
// already means something (drawing, a press-and-hold menu). The setup button keeps working.
void hab_board_setup_hold_enable(bool enable);

// For board and group code: where the setup watcher reads the touch screen. `read` returns
// true and the point while touched; it must be cheap and safe to call from any task.
typedef bool (*hab_board_touch_state_t)(uint16_t *x, uint16_t *y);
void hab_board_set_touch_state(hab_board_touch_state_t read);

#ifdef __cplusplus
}
#endif
