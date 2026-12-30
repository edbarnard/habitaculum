#include "hab_board_spi.h"
#include "hab_board.h"

#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"

static const char *TAG = "hab_spi";

static const uint32_t *s_keys;
static int s_n_keys;
static lv_display_t *s_disp;
static esp_lcd_panel_handle_t s_panel;
static hab_spi_panel_t s_p;

// Turns the picture `degrees` clockwise from the panel's own orientation. esp_lvgl_port sets
// the controller's swap and mirror bits when LVGL's rotation changes; the visible area's
// offset in the controller's memory moves with them, which is ours to set:
//   90: swap + mirror y, 180: mirror x + y, 270: swap + mirror x (esp_lvgl_port's choice).
static void rotate(int degrees)
{
    static const lv_display_rotation_t lv_rot[] = {LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90,
                                                   LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270};
    const int r = (degrees / 90) % 4;
    lv_display_set_rotation(s_disp, lv_rot[r]);
    const bool swap = r == 1 || r == 3;
    const bool mx = r == 2 || r == 3;
    const bool my = r == 1 || r == 2;
    const int ox = mx ? s_p.mem_w - s_p.w - s_p.gap_x : s_p.gap_x;
    const int oy = my ? s_p.mem_h - s_p.h - s_p.gap_y : s_p.gap_y;
    esp_lcd_panel_set_gap(s_panel, swap ? oy : ox, swap ? ox : oy);
}

esp_err_t hab_board_display_set_rotation(int degrees)
{
    if (degrees < 0 || degrees % 90 != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    lvgl_port_lock(0);
    rotate(s_p.rotation + degrees);
    lv_obj_invalidate(lv_screen_active());
    lvgl_port_unlock();
    return ESP_OK;
}

// Buttons as keys: report the first one held. Called from LVGL's task.
static void keypad_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static uint32_t last_key;
    data->state = LV_INDEV_STATE_RELEASED;
    for (int i = 0; i < s_n_keys; i++) {
        if (s_keys[i] && hab_board_button_pressed(i)) {
            last_key = s_keys[i];
            data->state = LV_INDEV_STATE_PRESSED;
            break;
        }
    }
    data->key = last_key;  // LVGL wants the released key too
}

lv_display_t *hab_spi_display_start(const hab_spi_panel_t *p)
{
    const uint16_t lines = p->buf_lines ? p->buf_lines : 40;
    const spi_bus_config_t bus = {
        .mosi_io_num = p->mosi,
        .miso_io_num = -1,
        .sclk_io_num = p->sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = p->w * lines * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(p->host, &bus, SPI_DMA_CH_AUTO));

    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = p->dc,
        .cs_gpio_num = p->cs,
        .pclk_hz = p->pclk_hz,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)p->host, &io_cfg, &io));

    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = p->rst,
        .rgb_ele_order = p->bgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, p->invert));

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 4;
    port_cfg.task_stack = 8192;
    port_cfg.task_affinity = 1;  // core 1; Wi-Fi runs on core 0
    port_cfg.timer_period_ms = 5;
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = (uint32_t)p->w * lines,
        .double_buffer = true,
        .hres = p->w,
        .vres = p->h,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = true,
            .swap_bytes = true,  // the panel wants the high byte first
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    assert(disp);
    s_disp = disp;
    s_panel = panel;
    s_p = *p;
    lvgl_port_lock(0);
    rotate(p->rotation);  // the board's usual orientation
    lvgl_port_unlock();
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    if (p->n_keys > 0) {
        s_keys = p->keys;
        s_n_keys = p->n_keys;
        lvgl_port_lock(0);
        lv_group_t *group = lv_group_create();
        lv_group_set_default(group);  // widgets created from now on can take focus
        lv_indev_t *keypad = lv_indev_create();
        lv_indev_set_type(keypad, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_display(keypad, disp);
        lv_indev_set_read_cb(keypad, keypad_read_cb);
        lv_indev_set_group(keypad, group);
        lvgl_port_unlock();
    }
    ESP_LOGI(TAG, "%ux%u ST7789 on SPI at %lu MHz, turned %d degrees, 2 buffers of %u lines; LVGL %d.%d.%d",
             p->w, p->h, (unsigned long)(p->pclk_hz / 1000000), p->rotation, lines, LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR,
             LVGL_VERSION_PATCH);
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
