#pragma once

/* Wiring and limits that differ between the supported boards. The build option
 * WARHOG_BOARD selects one through sdkconfig; host tests define the symbol. */
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif

#if CONFIG_WARHOG_BOARD_WS_C5_35

#include "board_ws_c5_35.h"

#else /* Waveshare ESP32-C5-Touch-LCD-2.8 */

#include <stdbool.h>

enum {
    PIN_SDA = 0, PIN_SCL = 1, PIN_TOUCH_INT = 5,
    PIN_SPI_CLK = 6, PIN_SPI_MOSI = 7, PIN_SPI_MISO = 8,
    PIN_LCD_DC = 9, PIN_LCD_CS = 10, PIN_GPS_TX = 11, PIN_GPS_RX = 12,
    PIN_SD_CS = 23,
    CH32_ADDR = 0x24, TOUCH_ADDR = 0x58,
    CH32_DIRECTION = 0x02, CH32_OUTPUT = 0x03, CH32_PWM = 0x05, CH32_BATTERY_ADC = 0x06,
    NATIVE_WIDTH = 240, NATIVE_HEIGHT = 320, STRIP_ROWS = 20, BAND_ROWS = 16,
    /* Every drawn pixel is one pixel of the glass. */
    SCALE_COLUMNS_IN = 1, SCALE_COLUMNS_OUT = 1, SCALE_ROWS_IN = 1, SCALE_ROWS_OUT = 1,
    BOARD_I2C_HZ = 400000, SD_MAX_KHZ = 20000, SD_MOUNT_TRIES = 1, FIRST_LIGHT_DELAY_MS = 0
};
static const bool PANEL_MIRROR_X = false;

#endif
