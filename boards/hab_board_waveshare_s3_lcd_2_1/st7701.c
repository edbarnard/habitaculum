// ST7701S setup for the 2.1" round panel.
//
// The controller is configured once over a 9-bit 3-wire SPI link (MOSI GPIO1, SCLK GPIO2, CS on
// IO-expander EXIO3); after that, pixels stream over the 16-bit RGB bus (hab_board_rgb).
// The init sequence is transcribed from Waveshare's demo (ESP32-S3-Touch-LCD-2.1-Demo.zip).
#include "board_priv.h"

#include "driver/spi_master.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "st7701";

#define LCD_SPI_HOST SPI2_HOST
#define LCD_SPI_MOSI 1
#define LCD_SPI_SCLK 2

typedef struct {
    uint8_t cmd;
    uint8_t len;
    uint8_t data[16];
    uint16_t delay_ms;
} lcd_init_cmd_t;

// Vendor init sequence for the 2.1" panel, transcribed from Waveshare's demo.
static const lcd_init_cmd_t s_init_cmds[] = {
    {0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x10}, 0},  // Command2 BK0
    {0xC0, 2, {0x3B, 0x00}, 0},
    {0xC1, 2, {0x0B, 0x02}, 0},
    {0xC2, 2, {0x07, 0x02}, 0},
    {0xCC, 1, {0x10}, 0},
    {0xCD, 1, {0x08}, 0},
    {0xB0, 16, {0x00, 0x11, 0x16, 0x0E, 0x11, 0x06, 0x05, 0x09, 0x08, 0x21, 0x06, 0x13, 0x10, 0x29, 0x31, 0x18}, 0},
    {0xB1, 16, {0x00, 0x11, 0x16, 0x0E, 0x11, 0x07, 0x05, 0x09, 0x09, 0x21, 0x05, 0x13, 0x11, 0x2A, 0x31, 0x18}, 0},
    {0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x11}, 0},  // Command2 BK1
    {0xB0, 1, {0x6D}, 0},
    {0xB1, 1, {0x37}, 0},
    {0xB2, 1, {0x81}, 0},
    {0xB3, 1, {0x80}, 0},
    {0xB5, 1, {0x43}, 0},
    {0xB7, 1, {0x85}, 0},
    {0xB8, 1, {0x20}, 0},
    {0xC1, 1, {0x78}, 0},
    {0xC2, 1, {0x78}, 0},
    {0xD0, 1, {0x88}, 0},
    {0xE0, 3, {0x00, 0x00, 0x02}, 0},
    {0xE1, 11, {0x03, 0xA0, 0x00, 0x00, 0x04, 0xA0, 0x00, 0x00, 0x00, 0x20, 0x20}, 0},
    {0xE2, 13, {0}, 0},
    {0xE3, 4, {0x00, 0x00, 0x11, 0x00}, 0},
    {0xE4, 2, {0x22, 0x00}, 0},
    {0xE5, 16, {0x05, 0xEC, 0xA0, 0xA0, 0x07, 0xEE, 0xA0, 0xA0, 0, 0, 0, 0, 0, 0, 0, 0}, 0},
    {0xE6, 4, {0x00, 0x00, 0x11, 0x00}, 0},
    {0xE7, 2, {0x22, 0x00}, 0},
    {0xE8, 16, {0x06, 0xED, 0xA0, 0xA0, 0x08, 0xEF, 0xA0, 0xA0, 0, 0, 0, 0, 0, 0, 0, 0}, 0},
    {0xEB, 7, {0x00, 0x00, 0x40, 0x40, 0x00, 0x00, 0x00}, 0},
    {0xED, 16, {0xFF, 0xFF, 0xFF, 0xBA, 0x0A, 0xBF, 0x45, 0xFF, 0xFF, 0x54, 0xFB, 0xA0, 0xAB, 0xFF, 0xFF, 0xFF}, 0},
    {0xEF, 6, {0x10, 0x0D, 0x04, 0x08, 0x3F, 0x1F}, 0},
    {0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x13}, 0},  // Command2 BK3
    {0xEF, 1, {0x08}, 0},
    {0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x00}, 0},  // back to Command1
    {0x36, 1, {0x00}, 0},                          // MADCTL
    {0x3A, 1, {0x66}, 0},                          // COLMOD
    {0x11, 0, {0}, 480},                        // Sleep out
    {0x20, 0, {0}, 120},                        // Inversion off
    {0x29, 0, {0}, 0},                             // Display on
};

// 9-bit SPI words: 1 D/C bit (0 = command, 1 = data) + 8 data bits.
static void spi_write9(spi_device_handle_t dev, bool is_data, uint8_t byte)
{
    spi_transaction_t t = {
        .cmd = is_data ? 1 : 0,
        .addr = byte,
    };
    spi_device_polling_transmit(dev, &t);
}

esp_err_t st7701_send_init(void)
{
    spi_bus_config_t bus = {
        .mosi_io_num = LCD_SPI_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = LCD_SPI_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_DISABLED), TAG, "spi bus");
    spi_device_interface_config_t devcfg = {
        .command_bits = 1,
        .address_bits = 8,
        .mode = 0,
        .clock_speed_hz = 4 * 1000 * 1000,
        .spics_io_num = -1,  // CS is on the IO expander
        .queue_size = 1,
    };
    spi_device_handle_t dev;
    ESP_RETURN_ON_ERROR(spi_bus_add_device(LCD_SPI_HOST, &devcfg, &dev), TAG, "spi dev");

    // Hardware reset, then select the controller for the whole sequence.
    board_exio_set(EXIO_LCD_RST, false);
    vTaskDelay(pdMS_TO_TICKS(10));
    board_exio_set(EXIO_LCD_RST, true);
    vTaskDelay(pdMS_TO_TICKS(50));
    board_exio_set(EXIO_LCD_CS, false);
    vTaskDelay(pdMS_TO_TICKS(10));

    for (size_t i = 0; i < sizeof(s_init_cmds) / sizeof(s_init_cmds[0]); i++) {
        const lcd_init_cmd_t *c = &s_init_cmds[i];
        spi_write9(dev, false, c->cmd);
        for (int j = 0; j < c->len; j++) {
            spi_write9(dev, true, c->data[j]);
        }
        if (c->delay_ms) {
            vTaskDelay(pdMS_TO_TICKS(c->delay_ms));
        }
    }

    board_exio_set(EXIO_LCD_CS, true);
    // GPIO1/2 are not needed after configuration.
    spi_bus_remove_device(dev);
    spi_bus_free(LCD_SPI_HOST);
    return ESP_OK;
}
