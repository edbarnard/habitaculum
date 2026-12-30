#include "hab_board.h"
#include "hab_board_image.h"

#include <stdlib.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hab_board";

// --- The board ID in the image (hab_board_image.h)

_Static_assert(sizeof(CONFIG_HAB_BOARD_ID) <= sizeof(((hab_image_desc_t *)0)->board_id), "HAB_BOARD_ID too long");

const __attribute__((section(".rodata_custom_desc"))) hab_image_desc_t hab_image_desc = {
    .magic = HAB_IMAGE_DESC_MAGIC,
    .board_id = CONFIG_HAB_BOARD_ID,
};

// --- Holding for setup, for any board: the setup button, or a still finger on the screen

#define TICK_MS 50
#define HINT_AFTER_MS 2000
#define STILL_PX 20  // a finger that moves further than this starts the count again

static uint32_t s_hold_ms;
static hab_board_hold_cb_t s_hold_cb;
static hab_board_hint_cb_t s_hint_cb;
static volatile hab_board_touch_state_t s_touch_state;
static volatile bool s_touch_hold_on = true;

void hab_board_set_touch_state(hab_board_touch_state_t read)
{
    s_touch_state = read;
}

void hab_board_setup_hold_enable(bool enable)
{
    s_touch_hold_on = enable;
}

static void hold_task(void *arg)
{
    const int button = hab_board_info()->setup_button;
    uint32_t button_held = 0, touch_held = 0, hinted = 0;
    uint16_t x0 = 0, y0 = 0;
    bool fired = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));

        bool button_down = button >= 0 && hab_board_button_pressed(button);
        button_held = button_down ? button_held + TICK_MS : 0;

        uint16_t x, y;
        hab_board_touch_state_t read = s_touch_state;
        bool touch_down = s_touch_hold_on && read && read(&x, &y);
        if (!touch_down) {
            touch_held = 0;
        } else if (touch_held == 0 || abs(x - x0) > STILL_PX || abs(y - y0) > STILL_PX) {
            x0 = x;  // a new touch, or the finger moved: count from here
            y0 = y;
            touch_held = TICK_MS;
        } else {
            touch_held += TICK_MS;
        }

        uint32_t held = button_held > touch_held ? button_held : touch_held;
        if (held == 0) {
            fired = false;  // everything released: ready for the next hold
        }
        uint32_t left = 0;
        if (!fired && held >= HINT_AFTER_MS && held < s_hold_ms) {
            left = (s_hold_ms - held + 999) / 1000;
        }
        if (left != hinted && s_hint_cb) {
            s_hint_cb(left);
        }
        hinted = left;
        if (!fired && held >= s_hold_ms) {
            fired = true;
            ESP_LOGI(TAG, "Held for setup (%s)", button_held >= s_hold_ms ? "button" : "screen");
            s_hold_cb();
        }
    }
}

void hab_board_watch_setup(uint32_t hold_ms, hab_board_hold_cb_t cb, hab_board_hint_cb_t hint)
{
    if (s_hold_cb || !cb) {
        return;
    }
    s_hold_ms = hold_ms;
    s_hint_cb = hint;
    s_hold_cb = cb;
    xTaskCreate(hold_task, "hab_hold", 4096, NULL, 3, NULL);
}

// --- HAB_BOARD_NONE: a board with nothing on it

#if CONFIG_HAB_BOARD_NONE
static const hab_board_info_t s_info = {.id = CONFIG_HAB_BOARD_ID, .name = "No board", .setup_button = -1};

esp_err_t hab_board_init(void) { return ESP_OK; }
const hab_board_info_t *hab_board_info(void) { return &s_info; }
void hab_board_backlight_set(uint8_t percent) { (void)percent; }
int hab_board_button_count(void) { return 0; }
bool hab_board_button_pressed(int index) { (void)index; return false; }
esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid) { (void)utc; *valid = false; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hab_board_rtc_write(const struct tm *utc) { (void)utc; return ESP_ERR_NOT_SUPPORTED; }
void hab_board_buzzer(bool on) { (void)on; }
esp_err_t hab_board_battery_read(hab_board_battery_t *out) { (void)out; return ESP_ERR_NOT_SUPPORTED; }
#endif
