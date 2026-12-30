// Waveshare ESP32-S3-Touch-LCD-2.1: ESP32-S3R8, 16 MB flash, 8 MB octal PSRAM. The board Porthole
// was built on; this code moved here from Porthole's components/board and main/display.c.
//
// From Waveshare's demo (ESP32-S3-Touch-LCD-2.1-Demo.zip, ESP-IDF example):
// - 480x480 round RGB panel, an ST7701S set up over 3-wire SPI first (st7701.c).
// - I2C on SDA 15, SCL 7: a TCA9554 IO expander at 0x20 (LCD reset, touch reset, LCD chip
//   select, buzzer), a CST820 touch controller at 0x15 and a PCF85063 real-time clock at 0x51.
// - Backlight PWM on GPIO 6. Buttons: BOOT (GPIO 0) and RST.
#include "hab_board.h"
#include "sdkconfig.h"
#include "hab_board_rgb.h"
#include "board_priv.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "waveshare21";

#define I2C_SDA 15
#define I2C_SCL 7
#define TCA9554_ADDR 0x20
#define TCA9554_REG_OUTPUT 0x01
#define TCA9554_REG_CONFIG 0x03
#define CST820_ADDR 0x15
#define PCF85063_ADDR 0x51
#define BOOT_GPIO 0

#define BACKLIGHT_GPIO 6
#define BACKLIGHT_RES LEDC_TIMER_13_BIT
#define BACKLIGHT_MAX ((1 << 13) - 1)

#define LCD_W 480
#define LCD_H 480

static const hab_board_info_t s_info = {
    .id = CONFIG_HAB_BOARD_ID,
    .name = "Waveshare ESP32-S3-Touch-LCD-2.1",
    .w = LCD_W,
    .h = LCD_H,
    .round = true,
    .inputs = HAB_IN_TOUCH | HAB_IN_BUTTONS,
    .has = HAB_HAS_RTC | HAB_HAS_BUZZER,
    .setup_button = 0,  // BOOT
};

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_exio, s_touch, s_rtc;
static SemaphoreHandle_t s_exio_lock;
static uint8_t s_exio_out;

// --- TCA9554 IO expander

static esp_err_t exio_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_exio, buf, sizeof(buf), 100);
}

esp_err_t board_exio_set(int bit, bool level)
{
    xSemaphoreTake(s_exio_lock, portMAX_DELAY);
    uint8_t next = level ? (s_exio_out | (1u << bit)) : (s_exio_out & ~(1u << bit));
    esp_err_t err = exio_write(TCA9554_REG_OUTPUT, next);
    if (err == ESP_OK) {
        s_exio_out = next;
    }
    xSemaphoreGive(s_exio_lock);
    return err;
}

static i2c_master_dev_handle_t add_device(uint16_t addr)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    i2c_master_dev_handle_t dev = NULL;
    i2c_master_bus_add_device(s_bus, &cfg, &dev);
    return dev;
}

// --- Backlight: LEDC PWM

static esp_err_t backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BACKLIGHT_RES,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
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

// --- CST820 touch (CST816-family register map), single point

#define CST820_REG_FINGER_NUM 0x02  // followed by XH, XL, YH, YL
#define CST820_REG_DIS_AUTOSLEEP 0xFE

static void touch_start(void)
{
    s_touch = add_device(CST820_ADDR);
    board_exio_set(EXIO_TP_RST, false);
    vTaskDelay(pdMS_TO_TICKS(10));
    board_exio_set(EXIO_TP_RST, true);
    vTaskDelay(pdMS_TO_TICKS(50));
    // Keep the controller awake so polling never hits a sleeping (NACKing) chip.
    uint8_t cmd[2] = {CST820_REG_DIS_AUTOSLEEP, 0x01};
    i2c_master_transmit(s_touch, cmd, sizeof(cmd), 50);
}

static bool touch_read(uint16_t *x, uint16_t *y)
{
    uint8_t reg = CST820_REG_FINGER_NUM, buf[5];
    if (!s_touch || i2c_master_transmit_receive(s_touch, &reg, 1, buf, sizeof(buf), 50) != ESP_OK) {
        return false;
    }
    if ((buf[0] & 0x0F) == 0) {
        return false;
    }
    *x = ((buf[1] & 0x0F) << 8) | buf[2];
    *y = ((buf[3] & 0x0F) << 8) | buf[4];
    return *x < LCD_W && *y < LCD_H;
}

// --- PCF85063 real-time clock. Holds UTC, so time-zone and DST changes never touch it.

#define RTC_REG_CTRL1 0x00
#define RTC_REG_SECONDS 0x04  // seconds..years: 7 consecutive BCD registers
#define RTC_CTRL1_12_24 0x02
#define RTC_SECONDS_OS 0x80   // oscillator-stopped flag: the time isn't trustworthy

static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin2bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static esp_err_t rtc_init(void)
{
    s_rtc = add_device(PCF85063_ADDR);
    ESP_RETURN_ON_FALSE(s_rtc, ESP_FAIL, TAG, "rtc device");
    // Make sure the hours register is in 24-hour mode.
    uint8_t reg = RTC_REG_CTRL1, ctrl1;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_rtc, &reg, 1, &ctrl1, 1, 50), TAG, "read ctrl1");
    if (ctrl1 & RTC_CTRL1_12_24) {
        uint8_t w[2] = {RTC_REG_CTRL1, (uint8_t)(ctrl1 & ~RTC_CTRL1_12_24)};
        ESP_RETURN_ON_ERROR(i2c_master_transmit(s_rtc, w, sizeof(w), 50), TAG, "write ctrl1");
    }
    return ESP_OK;
}

esp_err_t hab_board_rtc_read(struct tm *utc, bool *valid)
{
    *valid = false;
    ESP_RETURN_ON_FALSE(s_rtc, ESP_ERR_INVALID_STATE, TAG, "no rtc");
    uint8_t reg = RTC_REG_SECONDS, b[7];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_rtc, &reg, 1, b, sizeof(b), 50), TAG, "read");
    *utc = (struct tm){
        .tm_sec = bcd2bin(b[0] & 0x7F),
        .tm_min = bcd2bin(b[1] & 0x7F),
        .tm_hour = bcd2bin(b[2] & 0x3F),
        .tm_mday = bcd2bin(b[3] & 0x3F),
        .tm_wday = b[4] & 0x07,
        .tm_mon = bcd2bin(b[5] & 0x1F) - 1,
        .tm_year = bcd2bin(b[6]) + 100,  // the registers hold 2000..2099
    };
    *valid = !(b[0] & RTC_SECONDS_OS) && utc->tm_year >= 124;  // 2024 or later
    return ESP_OK;
}

esp_err_t hab_board_rtc_write(const struct tm *utc)
{
    ESP_RETURN_ON_FALSE(s_rtc, ESP_ERR_INVALID_STATE, TAG, "no rtc");
    uint8_t w[8] = {
        RTC_REG_SECONDS,
        bin2bcd(utc->tm_sec),  // also clears the oscillator-stopped flag
        bin2bcd(utc->tm_min),
        bin2bcd(utc->tm_hour),
        bin2bcd(utc->tm_mday),
        (uint8_t)utc->tm_wday,
        bin2bcd(utc->tm_mon + 1),
        bin2bcd(utc->tm_year % 100),
    };
    return i2c_master_transmit(s_rtc, w, sizeof(w), 50);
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

    s_exio = add_device(TCA9554_ADDR);
    ESP_RETURN_ON_FALSE(s_exio, ESP_FAIL, TAG, "IO expander");
    s_exio_lock = xSemaphoreCreateMutex();
    // Resets and chip select idle high; buzzer (active high) off. Outputs are set before the
    // pins switch to output, so nothing glitches.
    s_exio_out = 0xFF & ~(1u << EXIO_BUZZER);
    ESP_RETURN_ON_ERROR(exio_write(TCA9554_REG_OUTPUT, s_exio_out), TAG, "IO expander outputs");
    ESP_RETURN_ON_ERROR(exio_write(TCA9554_REG_CONFIG, 0x00), TAG, "IO expander config");

    if (rtc_init() != ESP_OK) {
        ESP_LOGW(TAG, "Real-time clock not answering");
        s_rtc = NULL;
    }
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");  // starts dark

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
    if (percent > 100) {
        percent = 100;
    }
    // Square law: roughly even steps to the eye, and fine control when dim.
    uint32_t duty = (uint32_t)BACKLIGHT_MAX * percent * percent / 10000;
    if (percent > 0 && duty == 0) {
        duty = 1;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

int hab_board_button_count(void)
{
    return 1;
}

bool hab_board_button_pressed(int index)
{
    return index == 0 && gpio_get_level(BOOT_GPIO) == 0;
}

void hab_board_buzzer(bool on)
{
    if (s_exio) {
        board_exio_set(EXIO_BUZZER, on);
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
    ESP_ERROR_CHECK(st7701_send_init());
    touch_start();
    const hab_rgb_panel_t panel = {
        .w = LCD_W,
        .h = LCD_H,
        .pclk_hz = 18 * 1000 * 1000,  // about 66 frames a second with these porches
        .hsync_pulse = 8, .hsync_back = 10, .hsync_front = 50,
        .vsync_pulse = 3, .vsync_back = 8, .vsync_front = 8,
        .pclk_active_neg = false,
        .de = 40, .vsync = 39, .hsync = 38, .pclk = 41, .disp = -1,
        .data = {
            5, 45, 48, 47, 21,       // B0-B4
            14, 13, 12, 11, 10, 9,   // G0-G5
            46, 3, 8, 18, 17,        // R0-R4
        },
        .touch_read = touch_read,
    };
    return hab_rgb_display_start(&panel);
}
