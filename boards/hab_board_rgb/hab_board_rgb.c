#include "hab_board_rgb.h"
#include "hab_board.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"

static const char *TAG = "hab_rgb";

static hab_rgb_touch_read_t s_touch_read;
static volatile uint32_t s_touch_last;  // pressed << 31 | x << 16 | y: one word, so readers see one reading

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint16_t x, y;
    if (s_touch_read(&x, &y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
        s_touch_last = 1u << 31 | (uint32_t)(x & 0x7FFF) << 16 | y;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
        s_touch_last = 0;
    }
}

// For the setup hold (hab_board_watch_setup): the last reading LVGL took, so the touch chip
// has only one reader.
static bool touch_state(uint16_t *x, uint16_t *y)
{
    uint32_t v = s_touch_last;
    *x = (v >> 16) & 0x7FFF;
    *y = v & 0xFFFF;
    return v >> 31;
}

lv_display_t *hab_rgb_display_start(const hab_rgb_panel_t *p)
{
    const size_t bounce_px = (size_t)p->w * (p->bounce_lines ? p->bounce_lines : 20);
    esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = p->pclk_hz,
            .h_res = p->w,
            .v_res = p->h,
            .hsync_pulse_width = p->hsync_pulse,
            .hsync_back_porch = p->hsync_back,
            .hsync_front_porch = p->hsync_front,
            .vsync_pulse_width = p->vsync_pulse,
            .vsync_back_porch = p->vsync_back,
            .vsync_front_porch = p->vsync_front,
            .flags.pclk_active_neg = p->pclk_active_neg,
        },
        .data_width = 16,
        .num_fbs = 2,
        .bounce_buffer_size_px = bounce_px,
        .dma_burst_size = 64,
        .hsync_gpio_num = p->hsync,
        .vsync_gpio_num = p->vsync,
        .de_gpio_num = p->de,
        .pclk_gpio_num = p->pclk,
        .disp_gpio_num = p->disp,
        .flags.fb_in_psram = true,
    };
    for (int i = 0; i < 16; i++) {
        cfg.data_gpio_nums[i] = p->data[i];
    }
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 4;
    port_cfg.task_stack = 8192;
    port_cfg.task_affinity = 1;  // core 1; Wi-Fi runs on core 0
    port_cfg.timer_period_ms = 5;
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .panel_handle = panel,
        .buffer_size = (uint32_t)p->w * p->h,
        .double_buffer = true,
        .hres = p->w,
        .vres = p->h,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_spiram = true,
            .direct_mode = true,
        },
    };
    const lvgl_port_display_rgb_cfg_t rgb_cfg = {
        .flags = {
            .bb_mode = true,
            .avoid_tearing = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp_rgb(&disp_cfg, &rgb_cfg);
    assert(disp);

    if (p->touch_read) {
        s_touch_read = p->touch_read;
        lvgl_port_lock(0);
        lv_indev_t *touch = lv_indev_create();
        lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
        lv_indev_set_display(touch, disp);
        lv_indev_set_read_cb(touch, touch_read_cb);
        lvgl_port_unlock();
        hab_board_set_touch_state(touch_state);
    }
    ESP_LOGI(TAG, "%ux%u RGB panel at %lu MHz, 2 frame buffers in PSRAM, bounce %u px; LVGL %d.%d.%d",
             p->w, p->h, (unsigned long)(p->pclk_hz / 1000000), (unsigned)bounce_px, LVGL_VERSION_MAJOR,
             LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    return disp;
}

bool hab_board_display_lock(uint32_t timeout_ms)
{
    return lvgl_port_lock(timeout_ms);
}

void hab_board_display_unlock(void)
{
    lvgl_port_unlock();
}

esp_err_t hab_board_display_set_rotation(int degrees)
{
    return degrees % 360 == 0 ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}
