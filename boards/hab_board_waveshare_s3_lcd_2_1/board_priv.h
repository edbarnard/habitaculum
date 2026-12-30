// Shared between this board's files.
#pragma once

#include <stdbool.h>
#include "esp_err.h"

// TCA9554 IO expander (I2C 0x20) bits: EXIO1..EXIO8 = bit 0..7.
#define EXIO_LCD_RST 0
#define EXIO_TP_RST  1
#define EXIO_LCD_CS  2
#define EXIO_BUZZER  7

esp_err_t board_exio_set(int bit, bool level);

// Sends the ST7701S its setup sequence over 3-wire SPI; the RGB panel can start after this.
esp_err_t st7701_send_init(void);
