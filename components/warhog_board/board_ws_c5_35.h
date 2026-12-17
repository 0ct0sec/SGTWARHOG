/* SPDX-License-Identifier: MIT
 * The pins and the bus speed follow ESP32-C5-BSP. See LICENSE-WS-C5-35. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "picture_scale.h"

/* Waveshare ESP32-C5-Touch-LCD-3.5: an ST7796 panel (320x480) and an FT6336
 * touch controller, both reset through a CH32V006 I/O expander that also sets
 * the backlight, and an AXP2101 power chip. GPIO11/12 carry the camera on some
 * units and the header's UART does not reach the chip, so there is no GPS UART. */
enum {
    PIN_SDA = 27, PIN_SCL = 26, PIN_TOUCH_INT = 3,
    PIN_SPI_CLK = 6, PIN_SPI_MOSI = 7, PIN_SPI_MISO = 2,
    PIN_LCD_DC = 5, PIN_LCD_CS = 8, PIN_SD_CS = 9,
    CH32_ADDR = 0x24, TOUCH_ADDR = 0x38, PMIC_ADDR = 0x34,
    CH32_DIRECTION = 0x02, CH32_OUTPUT = 0x03, CH32_PWM = 0x05,
    PICTURE_COLUMNS = 284, /* 426 of the 480 shown, which 320 rows make 4:3. */
    NATIVE_WIDTH = 320, NATIVE_HEIGHT = 480, STRIP_ROWS = 10, BAND_ROWS = 15,
    /* The bus runs over the panel's flex cable. 100 kHz is the speed shown to
     * hold there. */
    BOARD_I2C_HZ = 100000,
    /* 10, 16 and 20 MHz all read back clean while the screen redrew. 20 is barely
     * faster than 16. */
    SD_MAX_KHZ = 16000,
    /* A chip reset does not cut the card's power. One caught at work can miss its
     * first start-up, and that looks the same as no card. */
    SD_MOUNT_TRIES = 3,
    /* The panel needs a few refreshes before its first picture is clean. */
    FIRST_LIGHT_DELAY_MS = 150
};
static const bool PANEL_MIRROR_X = true;

/* Call before the I2C driver takes the pins. A chip reset that cuts a read short
 * leaves the answering chip holding SDA low, through every later reset. Returns
 * the clocks it took to free the line, 0 if it was free, or -1 if it stayed low. */
int ws35_free_i2c_lines(void);
esp_err_t ws35_start_expander(i2c_master_dev_handle_t expander);
esp_err_t ws35_start_touch(i2c_master_dev_handle_t touch);
esp_err_t ws35_start_panel(esp_lcd_panel_io_handle_t io);

/* Contacts on the glass in its native portrait coordinates. The position is set
 * for a single contact. Reads nothing while the interrupt line says no finger. */
esp_err_t ws35_read_touch(i2c_master_dev_handle_t touch, unsigned *contacts,
                          unsigned *native_x, unsigned *native_y);

esp_err_t ws35_start_battery(i2c_master_dev_handle_t pmic);
esp_err_t ws35_read_battery_mv(i2c_master_dev_handle_t pmic, uint16_t *millivolts);
