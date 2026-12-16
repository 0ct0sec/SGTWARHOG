/* SPDX-FileCopyrightText: 2022-2023 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: 2022 lewis he
 * SPDX-FileCopyrightText: 2026 RocketGod
 * SPDX-FileCopyrightText: 2026 slickrick773
 * SPDX-License-Identifier: MIT AND Apache-2.0
 * Board bring-up for the Waveshare ESP32-C5-Touch-LCD-3.5.
 * ESP32-C5-BSP (MIT): the pins, the expander's order and timings, the touch handling.
 * WardriveESP (MIT): the battery read, the layout and first four lines of the ST7796
 * start-up table. Its port to this board (MIT): freeing a stuck I2C line.
 * XPowersLib (MIT): the AXP2101's register numbers and bit masks.
 * Waveshare (Apache-2.0): the ST7796 panel-tuning commands, from esp_lcd_st7796.c in
 * its ESP32-C5-Touch-LCD-3.5 factory example.
 * LICENSE-WS-C5-35 beside this file keeps their notices.
 */
#include "board_ws_c5_35.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
    WS35_I2C_TIMEOUT_MS = 30,
    EXIO_TOUCH_RESET = 0x01, EXIO_LCD_RESET = 0x02, EXIO_AMPLIFIER = 0x20,
    EXIO_DRIVEN = EXIO_TOUCH_RESET | EXIO_LCD_RESET | EXIO_AMPLIFIER,
    FT_STATUS = 0x02, FT_THRESHOLD = 0x80, FT_CHIP_ID = 0xA3, FT_INT_MODE = 0xA4,
    AXP_STATUS = 0x00, AXP_CHIP_ID = 0x03, AXP_ADC_ENABLE = 0x30, AXP_BATTERY_MV = 0x34,
    AXP_BATTERY_DETECT = 0x68
};

static const char *WS35_TAG = "warhog_ws35";

static esp_err_t write_register(i2c_master_dev_handle_t device, uint8_t reg, uint8_t value)
{
    const uint8_t command[] = {reg, value};
    return i2c_master_transmit(device, command, sizeof(command), WS35_I2C_TIMEOUT_MS);
}

static esp_err_t read_registers(i2c_master_dev_handle_t device, uint8_t reg, uint8_t *data, size_t size)
{
    return i2c_master_transmit_receive(device, &reg, 1, data, size, WS35_I2C_TIMEOUT_MS);
}

int ws35_free_i2c_lines(void)
{
    /* Both lines have pull-ups on the board. Clock high with data low is a chip
     * waiting for the rest of a byte. Open drain only: nothing is driven high. */
    const gpio_config_t released = {
        .pin_bit_mask = (1ULL << PIN_SDA) | (1ULL << PIN_SCL),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE
    };
    if (gpio_config(&released) != ESP_OK) return -1;
    esp_rom_delay_us(50);
    if (gpio_get_level(PIN_SDA)) return 0;

    enum { most_clocks = 27, half_period_us = 5 };
    int clocks = 0;
    gpio_set_level(PIN_SCL, 1);
    gpio_set_direction(PIN_SCL, GPIO_MODE_INPUT_OUTPUT_OD);
    while (clocks < most_clocks && !gpio_get_level(PIN_SDA)) {
        gpio_set_level(PIN_SCL, 0);
        esp_rom_delay_us(half_period_us);
        gpio_set_level(PIN_SCL, 1);
        esp_rom_delay_us(half_period_us);
        ++clocks;
    }
    const bool freed = gpio_get_level(PIN_SDA);
    if (freed) {
        /* A stop: data low, then released, while the clock stays high. */
        gpio_set_level(PIN_SDA, 1);
        gpio_set_direction(PIN_SDA, GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level(PIN_SDA, 0);
        esp_rom_delay_us(half_period_us);
        gpio_set_level(PIN_SDA, 1);
        esp_rom_delay_us(half_period_us);
    }
    gpio_reset_pin(PIN_SDA);
    gpio_reset_pin(PIN_SCL);
    return freed ? clocks : -1;
}

esp_err_t ws35_start_expander(i2c_master_dev_handle_t expander)
{
    /* The expander keeps its state through a chip reset, so start from dark and
     * from known outputs. One reset pulse each for the panel and the touch chip.
     * The amplifier line ends low: nothing here plays sound. */
    static const struct { uint8_t reg, value; uint16_t wait_ms; } steps[] = {
        {CH32_PWM, 0, 0}, {CH32_DIRECTION, 0xFF, 0}, {CH32_OUTPUT, 0, 0},
        {CH32_PWM, 0, 0}, {CH32_DIRECTION, EXIO_DRIVEN, 0},
        {CH32_OUTPUT, EXIO_TOUCH_RESET | EXIO_LCD_RESET, 50},
        {CH32_OUTPUT, 0, 50},
        {CH32_OUTPUT, EXIO_DRIVEN, 50},
        {CH32_OUTPUT, EXIO_DRIVEN & ~EXIO_LCD_RESET, 20}, {CH32_OUTPUT, EXIO_DRIVEN, 120},
        {CH32_OUTPUT, EXIO_DRIVEN & ~EXIO_TOUCH_RESET, 20}, {CH32_OUTPUT, EXIO_DRIVEN, 300},
        {CH32_OUTPUT, EXIO_DRIVEN & ~EXIO_AMPLIFIER, 0}
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        ESP_RETURN_ON_ERROR(write_register(expander, steps[i].reg, steps[i].value), WS35_TAG, "expander");
        if (steps[i].wait_ms) vTaskDelay(pdMS_TO_TICKS(steps[i].wait_ms));
    }
    return ESP_OK;
}

esp_err_t ws35_start_touch(i2c_master_dev_handle_t touch)
{
    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(read_registers(touch, FT_CHIP_ID, &id, 1), WS35_TAG, "touch ID");
    ESP_RETURN_ON_FALSE(id == 0x64, ESP_ERR_INVALID_RESPONSE, WS35_TAG, "touch ID 0x%02x", id);
    ESP_RETURN_ON_ERROR(write_register(touch, FT_THRESHOLD, 12), WS35_TAG, "touch threshold");
    /* Hold the interrupt line low for as long as a finger is down. */
    ESP_RETURN_ON_ERROR(write_register(touch, FT_INT_MODE, 0), WS35_TAG, "touch interrupt mode");
    const gpio_config_t interrupt = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE
    };
    return gpio_config(&interrupt);
}

esp_err_t ws35_read_touch(i2c_master_dev_handle_t touch, unsigned *contacts,
                          unsigned *native_x, unsigned *native_y)
{
    *contacts = 0;
    if (gpio_get_level(PIN_TOUCH_INT)) return ESP_OK;
    uint8_t data[5];
    ESP_RETURN_ON_ERROR(read_registers(touch, FT_STATUS, data, sizeof(data)), WS35_TAG, "touch report");
    const unsigned points = data[0] & 0x0F;
    if (points > 2) return ESP_ERR_INVALID_RESPONSE;
    const unsigned x = (data[1] & 0x0F) << 8 | data[2], y = (data[3] & 0x0F) << 8 | data[4];
    if (points == 1 && (x >= NATIVE_WIDTH || y >= NATIVE_HEIGHT)) return ESP_ERR_INVALID_RESPONSE;
    *contacts = points;
    *native_x = x;
    *native_y = y;
    return ESP_OK;
}

esp_err_t ws35_start_panel(esp_lcd_panel_io_handle_t io)
{
    /* Waveshare's sequence for this glass. The ESP-IDF ST7789 driver draws to it
     * well, but its own start-up writes register B0h, which is another one here. */
    static const struct { uint8_t command, size, data[14]; uint8_t wait_ms; } steps[] = {
        {0x01, 0, {0}, 120},                    /* software reset */
        {0x11, 0, {0}, 120},                    /* sleep out */
        {0x36, 1, {0x48}, 0},                   /* portrait, columns mirrored, BGR */
        {0x3A, 1, {0x55}, 0},                   /* 16 bits per pixel */
        {0xF0, 1, {0xC3}, 0}, {0xF0, 1, {0x96}, 0}, /* unlock the command set */
        {0xB4, 1, {0x01}, 0}, {0xB7, 1, {0xC6}, 0},
        {0xC0, 2, {0x80, 0x45}, 0}, {0xC1, 1, {0x13}, 0},
        {0xC2, 1, {0xA7}, 0}, {0xC5, 1, {0x0A}, 0},
        {0xE8, 8, {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33}, 0},
        {0xE0, 14, {0xD0, 0x08, 0x0F, 0x06, 0x06, 0x33, 0x30, 0x33, 0x47, 0x17, 0x13, 0x13, 0x2B, 0x31}, 0},
        {0xE1, 14, {0xD0, 0x0A, 0x11, 0x0B, 0x09, 0x07, 0x2F, 0x33, 0x47, 0x38, 0x15, 0x16, 0x2C, 0x32}, 0},
        {0xF0, 1, {0x3C}, 0}, {0xF0, 1, {0x69}, 120} /* lock it again */
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, steps[i].command, steps[i].size ? steps[i].data : NULL,
                                                      steps[i].size), WS35_TAG, "panel start-up");
        if (steps[i].wait_ms) vTaskDelay(pdMS_TO_TICKS(steps[i].wait_ms));
    }
    return ESP_OK;
}

esp_err_t ws35_start_battery(i2c_master_dev_handle_t pmic)
{
    uint8_t id = 0, value = 0;
    ESP_RETURN_ON_ERROR(read_registers(pmic, AXP_CHIP_ID, &id, 1), WS35_TAG, "power chip ID");
    ESP_RETURN_ON_FALSE(id == 0x4A, ESP_ERR_INVALID_RESPONSE, WS35_TAG, "power chip ID 0x%02x", id);
    /* Only the battery detection and its voltage measurement are switched on. The
     * chip's supplies and charger stay as the board set them. */
    ESP_RETURN_ON_ERROR(read_registers(pmic, AXP_BATTERY_DETECT, &value, 1), WS35_TAG, "battery detection");
    ESP_RETURN_ON_ERROR(write_register(pmic, AXP_BATTERY_DETECT, value | 1), WS35_TAG, "battery detection");
    ESP_RETURN_ON_ERROR(read_registers(pmic, AXP_ADC_ENABLE, &value, 1), WS35_TAG, "battery voltage");
    return write_register(pmic, AXP_ADC_ENABLE, value | 1);
}

esp_err_t ws35_read_battery_mv(i2c_master_dev_handle_t pmic, uint16_t *millivolts)
{
    uint8_t status = 0, data[2];
    ESP_RETURN_ON_ERROR(read_registers(pmic, AXP_STATUS, &status, 1), WS35_TAG, "power status");
    if (!(status & 0x08)) return ESP_ERR_NOT_FOUND; /* No battery connected. */
    ESP_RETURN_ON_ERROR(read_registers(pmic, AXP_BATTERY_MV, data, sizeof(data)), WS35_TAG, "battery voltage");
    const unsigned mv = (data[0] & 0x1F) << 8 | data[1];
    if (mv < 2500 || mv > 4350) return ESP_ERR_INVALID_RESPONSE;
    *millivolts = (uint16_t)mv;
    return ESP_OK;
}
