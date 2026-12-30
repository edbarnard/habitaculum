// M5Stack StickS3: ESP32-S3-PICO-1-N8R8 (8 MB flash, 8 MB octal PSRAM).
//
// From docs.m5stack.com/en/core/StickS3 and M5Stack's own drivers (M5GFX board_detect for the
// StickS3, M5Unified's M5PM1 code):
// - 135x240 ST7789 (shown landscape, 240x135) on SPI3 at 40 MHz: MOSI 39, SCLK 40, CS 41, DC 45, RST 21; the visible area
//   starts at column 52, row 40 of the controller's memory; colours inverted.
// - Backlight PWM on GPIO 38 (M5GFX: 256 Hz, nothing visible below 16/255).
// - M5PM1 power chip at 0x6E on its own I2C bus (SDA 47, SCL 48, 100 kHz). Its GPIO2 switches
//   L3B, which powers the screen's backlight, the microphone and the speaker; its GPIO3 enables
//   the speaker amplifier. The power button belongs to the PM1 (one click on, two clicks off).
// - Buttons: KEY1 (front, GPIO 11) and KEY2 (side, GPIO 12), low when pressed.
// - Battery voltage and the power source from the PM1. No real-time clock (the PM1 has a
//   timer, not a calendar).
#include "hab_board.h"
#include "hab_board_spi.h"
#include "sdkconfig.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "sticks3";

#define I2C_SDA 47
#define I2C_SCL 48
#define PM1_ADDR 0x6E

// M5PM1 registers (M5Stack's M5PM1 driver)
#define PM1_DEVICE_ID 0x00  // 2 bytes, 0x2050
#define PM1_PWR_SRC 0x04    // flags: bit 0 USB (5VIN), bit 1 the 5V pins (5VINOUT), bit 2 battery
#define PM1_I2C_CFG 0x09    // low nibble: idle sleep timeout, 0 = never
#define PM1_WDT_CNT 0x0A    // 0 = watchdog off
#define PM1_GPIO_MODE 0x10  // 1 = output
#define PM1_GPIO_OUT 0x11
#define PM1_GPIO_DRV 0x13   // 1 = open drain
#define PM1_GPIO_FUNC 0x16  // 2 bits per pin (GPIO0-3), 00 = plain GPIO
#define PM1_VBAT 0x22       // battery voltage in mV, 2 bytes, low byte first (M5PM1 manual)
#define PM1_PIN_L3B 2       // screen backlight, microphone, speaker power
#define PM1_PIN_AMP 3       // speaker amplifier enable

#define KEY1_GPIO 11
#define KEY2_GPIO 12
#define BACKLIGHT_GPIO 38
#define BACKLIGHT_RES LEDC_TIMER_12_BIT
#define BACKLIGHT_MAX ((1 << 12) - 1)
#define BACKLIGHT_MIN (BACKLIGHT_MAX * 16 / 255)  // dimmer than this shows nothing

#define LCD_W 135
#define LCD_H 240

static const hab_board_info_t s_info = {
    .id = CONFIG_HAB_BOARD_ID,
    .name = "M5Stack StickS3",
    .w = LCD_H,  // landscape: the panel turned 90 degrees
    .h = LCD_W,
    .inputs = HAB_IN_BUTTONS,
    .has = HAB_HAS_BATTERY,
    .setup_button = 0,  // KEY1
};

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_pm1;

// --- M5PM1. It can stop answering for a moment (M5Unified retries too).

static esp_err_t pm1_read(uint8_t reg, uint8_t *buf, size_t len)
{
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 3 && err != ESP_OK; i++) {
        err = i2c_master_transmit_receive(s_pm1, &reg, 1, buf, len, 50);
        if (err != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    return err;
}

static esp_err_t pm1_write(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = {reg, val};
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 3 && err != ESP_OK; i++) {
        err = i2c_master_transmit(s_pm1, b, 2, 50);
        if (err != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    return err;
}

static esp_err_t pm1_bits(uint8_t reg, uint8_t mask, bool on)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(pm1_read(reg, &v, 1), TAG, "read 0x%02X", reg);
    return pm1_write(reg, on ? (v | mask) : (v & ~mask));
}

// A PM1 pin as a push-pull output at `level`.
static esp_err_t pm1_output(int pin, bool level)
{
    ESP_RETURN_ON_ERROR(pm1_bits(PM1_GPIO_FUNC, 0x03 << (pin * 2), false), TAG, "func");
    ESP_RETURN_ON_ERROR(pm1_bits(PM1_GPIO_OUT, 1u << pin, level), TAG, "out");  // level first: no glitch
    ESP_RETURN_ON_ERROR(pm1_bits(PM1_GPIO_DRV, 1u << pin, false), TAG, "drv");
    return pm1_bits(PM1_GPIO_MODE, 1u << pin, true);
}

static esp_err_t pm1_init(void)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = PM1_ADDR,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &cfg, &s_pm1), TAG, "add PM1");
    ESP_RETURN_ON_ERROR(pm1_write(PM1_I2C_CFG, 0x00), TAG, "PM1 not answering");  // no idle sleep
    pm1_write(PM1_WDT_CNT, 0x00);  // no watchdog
    uint8_t id[2] = {0};
    pm1_read(PM1_DEVICE_ID, id, 2);
    if ((id[1] << 8 | id[0]) != 0x2050) {
        ESP_LOGW(TAG, "M5PM1 ID 0x%02X%02X, expected 0x2050", id[1], id[0]);
    }
    ESP_RETURN_ON_ERROR(pm1_output(PM1_PIN_AMP, false), TAG, "speaker amp off");  // quiet
    ESP_RETURN_ON_ERROR(pm1_output(PM1_PIN_L3B, true), TAG, "screen power");
    return ESP_OK;
}

// --- Backlight: LEDC PWM

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BACKLIGHT_RES,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 256,  // as M5GFX drives it
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "ledc timer");
    ledc_channel_config_t ch = {
        .gpio_num = BACKLIGHT_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    return ledc_channel_config(&ch);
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
    if (pm1_init() != ESP_OK) {
        ESP_LOGW(TAG, "M5PM1 setup failed: the screen may stay dark");
    }
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");  // starts dark

    gpio_config_t keys = {
        .pin_bit_mask = (1ULL << KEY1_GPIO) | (1ULL << KEY2_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&keys);
    return ESP_OK;
}

const hab_board_info_t *hab_board_info(void)
{
    return &s_info;
}

void hab_board_backlight_set(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    // Square law above the dimmest visible level: even steps to the eye.
    uint32_t duty = percent == 0 ? 0
                                 : BACKLIGHT_MIN + (uint32_t)(BACKLIGHT_MAX - BACKLIGHT_MIN) * percent * percent / 10000;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

int hab_board_button_count(void)
{
    return 2;
}

bool hab_board_button_pressed(int index)
{
    switch (index) {
    case 0: return gpio_get_level(KEY1_GPIO) == 0;
    case 1: return gpio_get_level(KEY2_GPIO) == 0;
    default: return false;
    }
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
    (void)on;  // a speaker through an I2S codec, not a buzzer
}

// A single LiPo cell's resting voltage against charge, roughly; under load it reads a little low.
static uint8_t lipo_percent(uint16_t mv)
{
    static const uint16_t curve[][2] = {
        {4200, 100}, {4100, 90}, {4000, 78}, {3900, 65}, {3800, 50},
        {3700, 33},  {3600, 18}, {3500, 8},  {3400, 3},  {3300, 0},
    };
    if (mv >= curve[0][0]) {
        return 100;
    }
    for (size_t i = 1; i < sizeof(curve) / sizeof(curve[0]); i++) {
        if (mv >= curve[i][0]) {  // between two points: in proportion
            return curve[i][1] + (mv - curve[i][0]) * (curve[i - 1][1] - curve[i][1]) / (curve[i - 1][0] - curve[i][0]);
        }
    }
    return 0;
}

esp_err_t hab_board_battery_read(hab_board_battery_t *out)
{
    uint8_t v[2], src;
    ESP_RETURN_ON_FALSE(s_pm1, ESP_ERR_INVALID_STATE, TAG, "no PM1");
    ESP_RETURN_ON_ERROR(pm1_read(PM1_VBAT, v, 2), TAG, "battery voltage");
    ESP_RETURN_ON_ERROR(pm1_read(PM1_PWR_SRC, &src, 1), TAG, "power source");
    out->mv = v[0] | v[1] << 8;
    out->percent = lipo_percent(out->mv);
    out->external_power = (src & 0x03) != 0;  // M5PM1 manual: PWR_SRC is a bitmap of valid sources
    return ESP_OK;
}

// --- hab_board_display.h

lv_display_t *hab_board_display_start(void)
{
    // KEY1 presses the focused widget, KEY2 moves the focus on.
    static const uint32_t keys[] = {LV_KEY_ENTER, LV_KEY_NEXT};
    const hab_spi_panel_t panel = {
        .w = LCD_W,
        .h = LCD_H,
        .mem_w = 240, .mem_h = 320,
        .rotation = 90,  // landscape, the way it sits on a desk
        .host = SPI3_HOST,
        .mosi = 39, .sclk = 40, .cs = 41, .dc = 45, .rst = 21,
        .pclk_hz = 40 * 1000 * 1000,
        .gap_x = 52, .gap_y = 40,
        .invert = true,
        .keys = keys,
        .n_keys = 2,
    };
    return hab_spi_display_start(&panel);
}
