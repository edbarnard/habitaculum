#include "hab_board.h"

#include "sdkconfig.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "hab_board";

// --- The setup button, for any board

static uint32_t s_hold_ms;
static hab_board_hold_cb_t s_hold_cb;

static void hold_task(void *arg)
{
    const int button = hab_board_info()->setup_button;
    uint32_t held = 0;
    bool fired = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!hab_board_button_pressed(button)) {
            held = 0;
            fired = false;
            continue;
        }
        held += 50;
        if (held >= s_hold_ms && !fired) {
            fired = true;
            ESP_LOGI(TAG, "Setup button held");
            s_hold_cb();
        }
    }
}

void hab_board_watch_setup_button(uint32_t hold_ms, hab_board_hold_cb_t cb)
{
    if (s_hold_cb || !cb || hab_board_info()->setup_button < 0) {
        return;
    }
    s_hold_ms = hold_ms;
    s_hold_cb = cb;
    xTaskCreate(hold_task, "hab_hold", 2560, NULL, 3, NULL);
}

// --- HAB_BOARD_NONE: a board with nothing on it

#if CONFIG_HAB_BOARD_NONE
static const hab_board_info_t s_info = {.id = "none", .name = "No board", .setup_button = -1};

esp_err_t hab_board_init(void) { return ESP_OK; }
const hab_board_info_t *hab_board_info(void) { return &s_info; }
void hab_board_backlight_set(uint8_t percent) { (void)percent; }
int hab_board_button_count(void) { return 0; }
bool hab_board_button_pressed(int index) { (void)index; return false; }
esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid) { (void)utc; *valid = false; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t hab_board_rtc_write(const struct tm *utc) { (void)utc; return ESP_ERR_NOT_SUPPORTED; }
void hab_board_buzzer(bool on) { (void)on; }
#endif
