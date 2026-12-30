// Elecrow CrowPanel Advance 7.0" (hardware V1.3, V1.4 and V1.5; V1.4 changed the buttons and
// V1.5 the touch connector's packaging, not the pins). ESP32-S3-WROOM-1-N16R8.
//
// From Elecrow's V1.3-V1.5 ESP-IDF and ESPHome examples and the V1.5 schematic
// (github.com/Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480):
// - 800x480 RGB panel with no init sequence, no reset or DISP pin.
// - I2C on SDA 15, SCL 16: an STC8H1K28 helper chip at 0x30, which takes one-byte commands
//   (250 enables the touch controller, 0-244 set the backlight with 0 the brightest, 245 turns
//   it off, 246/247 the buzzer), and a GT911 touch controller, interrupt on GPIO 1.
// - Buttons: BOOT (GPIO 0) and RST. No real-time clock.
#include "hab_board.h"
#include "sdkconfig.h"
#include "hab_board_rgb.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "crowpanel7";

#define I2C_SDA 15
#define I2C_SCL 16
#define HELPER_ADDR 0x30
#define HELPER_TOUCH_ON 250
#define HELPER_BL_OFF 245
#define HELPER_BUZZER_ON 246
#define HELPER_BUZZER_OFF 247
#define BOOT_GPIO 0
#define TOUCH_INT_GPIO 1

#define LCD_W 800
#define LCD_H 480

static const hab_board_info_t s_info = {
    .id = CONFIG_HAB_BOARD_ID,
    .name = "Elecrow CrowPanel Advance 7.0\" (V1.3-V1.5)",
    .w = LCD_W,
    .h = LCD_H,
    .inputs = HAB_IN_TOUCH | HAB_IN_BUTTONS,
    .has = HAB_HAS_BUZZER,
    .setup_button = 0,  // BOOT
};

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_helper;
static i2c_master_dev_handle_t s_touch;
static uint16_t s_touch_addr;  // where the GT911 answered at start-up; 0 if it didn't

static esp_err_t helper_send(uint8_t cmd)
{
    return i2c_master_transmit(s_helper, &cmd, 1, 100);
}

// --- GT911 touch: registers are 16-bit, high byte first.

#define GT911_STATUS 0x814E  // bit 7: new data; low nibble: number of points
#define GT911_POINT1 0x814F  // track id, x lo, x hi, y lo, y hi, ...

static esp_err_t gt911_read(uint16_t reg, uint8_t *buf, size_t len)
{
    uint8_t r[2] = {reg >> 8, reg & 0xFF};
    return i2c_master_transmit_receive(s_touch, r, 2, buf, len, 50);
}

static esp_err_t gt911_write8(uint16_t reg, uint8_t v)
{
    uint8_t b[3] = {reg >> 8, reg & 0xFF, v};
    return i2c_master_transmit(s_touch, b, 3, 50);
}

static bool touch_read(uint16_t *x, uint16_t *y)
{
    static bool pressed;
    static uint16_t last_x, last_y;
    uint8_t status;
    if (!s_touch || gt911_read(GT911_STATUS, &status, 1) != ESP_OK) {
        return false;
    }
    if (status & 0x80) {  // a new report: take it, then hand the buffer back
        uint8_t p[5];
        pressed = (status & 0x0F) > 0 && gt911_read(GT911_POINT1, p, sizeof(p)) == ESP_OK;
        if (pressed) {
            last_x = p[1] | (p[2] << 8);
            last_y = p[3] | (p[4] << 8);
            pressed = last_x < LCD_W && last_y < LCD_H;
        }
        gt911_write8(GT911_STATUS, 0);
    }
    *x = last_x;
    *y = last_y;
    return pressed;
}

// The helper chip holds the GT911 in reset until it gets "touch on". Sending a backlight
// command first and looking for the GT911 100 ms later found nothing; this sequence works
// (which part matters wasn't pinned down): "touch on" before any backlight command, the
// GT911's interrupt line held low as it leaves reset (so it picks address 0x5D), and up to
// 2 s for it to answer, trying 0x14 too.
static void touch_power_up(void)
{
    gpio_config_t int_out = {.pin_bit_mask = 1ULL << TOUCH_INT_GPIO, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&int_out);
    gpio_set_level(TOUCH_INT_GPIO, 0);
    helper_send(HELPER_TOUCH_ON);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_direction(TOUCH_INT_GPIO, GPIO_MODE_INPUT);
    for (int ms = 0; ms <= 2000; ms += 50) {
        if (i2c_master_probe(s_bus, 0x5D, 20) == ESP_OK) {
            s_touch_addr = 0x5D;
        } else if (i2c_master_probe(s_bus, 0x14, 20) == ESP_OK) {
            s_touch_addr = 0x14;
        }
        if (s_touch_addr) {
            ESP_LOGI(TAG, "GT911 touch at 0x%02X after %d ms", s_touch_addr, ms);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    ESP_LOGW(TAG, "No GT911 touch controller found");
}

static void touch_start(void)
{
    if (!s_touch_addr) {
        return;
    }
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = s_touch_addr,
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(s_bus, &cfg, &s_touch) != ESP_OK) {
        s_touch = NULL;
    }
}

// --- hab_board.h

esp_err_t hab_board_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "I2C bus");
    i2c_device_config_t helper_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = HELPER_ADDR,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &helper_cfg, &s_helper), TAG, "helper chip");
    vTaskDelay(pdMS_TO_TICKS(50));  // as Elecrow's examples do, before the first command
    if (i2c_master_probe(s_bus, HELPER_ADDR, 50) != ESP_OK) {
        ESP_LOGW(TAG, "Helper chip at 0x30 not answering (not a V1.3-V1.5 board?)");
    }
    touch_power_up();
    helper_send(HELPER_BL_OFF);  // dark until the app has drawn something

    gpio_config_t boot = {.pin_bit_mask = 1ULL << BOOT_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&boot);
    return ESP_OK;
}

const hab_board_info_t *hab_board_info(void)
{
    return &s_info;
}

void hab_board_backlight_set(uint8_t percent)
{
    if (!s_helper) {
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    // 1-100% -> 244 (dimmest) .. 0 (brightest); 0% -> off.
    uint8_t cmd = percent == 0 ? HELPER_BL_OFF : (uint8_t)(244 - (percent - 1) * 244 / 99);
    helper_send(cmd);
}

int hab_board_button_count(void)
{
    return 1;
}

bool hab_board_button_pressed(int index)
{
    return index == 0 && gpio_get_level(BOOT_GPIO) == 0;
}

esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid)
{
    (void)utc;
    *valid = false;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t hab_board_rtc_write(const struct tm *utc)
{
    (void)utc;
    return ESP_ERR_NOT_SUPPORTED;
}

void hab_board_buzzer(bool on)
{
    if (s_helper) {
        helper_send(on ? HELPER_BUZZER_ON : HELPER_BUZZER_OFF);
    }
}

esp_err_t hab_board_battery_read(hab_board_battery_t *out)
{
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

// --- hab_board_display.h

lv_display_t *hab_board_display_start(void)
{
    touch_start();
    const hab_rgb_panel_t panel = {
        .w = LCD_W,
        .h = LCD_H,
        .pclk_hz = 16 * 1000 * 1000,  // Elecrow's IDF example; their ESPHome config uses 20 MHz
        .hsync_pulse = 4, .hsync_back = 8, .hsync_front = 8,
        .vsync_pulse = 4, .vsync_back = 8, .vsync_front = 8,
        .pclk_active_neg = true,
        .de = 42, .vsync = 41, .hsync = 40, .pclk = 39, .disp = -1,
        .data = {
            21, 47, 48, 45, 38,      // B0-B4
            9, 10, 11, 12, 13, 14,   // G0-G5
            7, 17, 18, 3, 46,        // R0-R4
        },
        .touch_read = s_touch ? touch_read : NULL,
    };
    return hab_rgb_display_start(&panel);
}
