/* SPDX-FileCopyrightText: 2015-2024 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: 2025 Waveshare
 * SPDX-License-Identifier: Apache-2.0
 * Board wiring and CH32/CST3530 register protocol adapted from Waveshare's
 * ESP32-C5-Touch-LCD-2.8 examples. See docs/HARDWARE.md for pinned sources.
 */
#include "warhog_board.h"

#include <limits.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "qmi8658.h"

enum {
    PIN_SDA = 0, PIN_SCL = 1, PIN_TOUCH_INT = 5,
    PIN_SPI_CLK = 6, PIN_SPI_MOSI = 7, PIN_SPI_MISO = 8,
    PIN_LCD_DC = 9, PIN_LCD_CS = 10, PIN_GPS_TX = 11, PIN_GPS_RX = 12,
    PIN_SD_CS = 23,
    CH32_ADDR = 0x24, TOUCH_ADDR = 0x58,
    CH32_DIRECTION = 0x02, CH32_OUTPUT = 0x03, CH32_PWM = 0x05, CH32_BATTERY_ADC = 0x06,
    NATIVE_WIDTH = 240, NATIVE_HEIGHT = 320, STRIP_ROWS = 20,
    I2C_TIMEOUT_MS = 30, BOOT_PROBE_ATTEMPTS = 16, BOOT_PROBE_DELAY_MS = 100,
    GPS_UART_EVENT_COUNT = 64
};

static const char *TAG = "warhog_board";
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t ch32_dev, touch_dev, gps_ddc_dev;
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t panel_io;
static SemaphoreHandle_t present_mutex, transfer_done, i2c_mutex;
static uint16_t *dma_strip;
static uint16_t *last_presented;
static uint16_t valid_strip_mask;
static bool panel_may_be_asleep, awaiting_lcd_completion;
static sdmmc_card_t *sd_card;
static esp_err_t sd_status = ESP_ERR_INVALID_STATE;
static esp_err_t init_status = ESP_ERR_INVALID_STATE;
static bool init_attempted, uart_ready;
static QueueHandle_t gps_uart_events;

static esp_err_t ch32_write(uint8_t reg, uint8_t value)
{
    const uint8_t command[] = { reg, value };
    return i2c_master_transmit(ch32_dev, command, sizeof(command), I2C_TIMEOUT_MS);
}

esp_err_t warhog_board_read_battery_mv(uint16_t *millivolts)
{
    if (!millivolts) return ESP_ERR_INVALID_ARG;
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(I2C_TIMEOUT_MS)) != pdTRUE) return ESP_ERR_TIMEOUT;

    /* R7 (200k) and R10 (100k) divide VBAT by three. The CH32 ADC is
     * 10-bit, little-endian, with a nominal 3.3 V supply reference. */
    enum { samples = 8, full_scale = 1023, full_scale_mv = 9900 };
    const uint8_t reg = CH32_BATTERY_ADC;
    unsigned sum = 0;
    esp_err_t result = ESP_OK;
    for (unsigned i = 0; i < samples; ++i) {
        uint8_t data[2];
        result = i2c_master_transmit_receive(ch32_dev, &reg, 1, data, sizeof(data), I2C_TIMEOUT_MS);
        if (result != ESP_OK) break;
        unsigned raw = ((unsigned)data[1] << 8) | data[0];
        /* Reject an open or implausible terminal reading before averaging. */
        if (raw * full_scale_mv < 2500U * full_scale || raw * full_scale_mv > 4350U * full_scale) {
            result = ESP_ERR_INVALID_RESPONSE;
            break;
        }
        sum += raw;
    }
    xSemaphoreGive(i2c_mutex);
    if (result == ESP_OK) {
        *millivolts = (uint16_t)((sum * full_scale_mv + samples * full_scale / 2) / (samples * full_scale));
    }
    return result;
}

/* Only board_start calls this, before other tasks can use the shared bus. */
static esp_err_t probe_onboard(const char *name, uint8_t address, bool *reset_used)
{
    unsigned attempt = 1;
    for (;;) {
        esp_err_t result = i2c_master_probe(i2c_bus, address, I2C_TIMEOUT_MS);
        if (result == ESP_OK) {
            if (attempt > 1) ESP_LOGI(TAG, "%s 0x%02x ready on probe %u", name, address, attempt);
            return ESP_OK;
        }
        if ((result != ESP_ERR_NOT_FOUND && result != ESP_ERR_TIMEOUT) || attempt == BOOT_PROBE_ATTEMPTS) {
            ESP_LOGE(TAG, "%s 0x%02x failed on probe %u: %s", name, address, attempt, esp_err_to_name(result));
            return result;
        }
        if (attempt == 1)
            ESP_LOGW(TAG, "%s 0x%02x probe: %s; retrying", name, address, esp_err_to_name(result));
        /* Give a booting peripheral time to acknowledge. A timeout, or five
         * consecutive NACKs, also warrants one bus clear across both probes. */
        if (!*reset_used && (result == ESP_ERR_TIMEOUT || attempt == 5)) {
            *reset_used = true;
            ESP_LOGW(TAG, "%s 0x%02x probe %u: %s; resetting I2C bus", name, address, attempt, esp_err_to_name(result));
            result = i2c_master_bus_reset(i2c_bus);
            if (result != ESP_OK) {
                ESP_LOGE(TAG, "%s 0x%02x bus reset failed: %s", name, address, esp_err_to_name(result));
                return result;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(BOOT_PROBE_DELAY_MS));
        ++attempt;
    }
}

static bool lcd_transfer_done(esp_lcd_panel_io_handle_t io,
                              esp_lcd_panel_io_event_data_t *event, void *context)
{
    (void)io;
    (void)event;
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &wake);
    /* The SPI panel layer has nowhere to pass this function's answer on, so the task
     * switch is asked for here. Without it the task that waits for the transfer stays
     * where it is until the next tick, up to a millisecond after every transfer. */
    if (wake == pdTRUE) portYIELD_FROM_ISR();
    return wake == pdTRUE;
}

static esp_err_t mount_sd_at_boot(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI2_HOST;
    slot.gpio_cs = PIN_SD_CS;
    const esp_vfs_fat_sdmmc_mount_config_t config = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024
    };
    return esp_vfs_fat_sdspi_mount(WARHOG_SD_MOUNT_POINT, &host, &slot,
                                 &config, &sd_card);
}

static esp_err_t board_start(void)
{
    present_mutex = xSemaphoreCreateMutex();
    transfer_done = xSemaphoreCreateBinary();
    i2c_mutex = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(present_mutex && transfer_done && i2c_mutex,
                        ESP_ERR_NO_MEM, TAG, "semaphores");
    dma_strip = heap_caps_malloc(NATIVE_WIDTH * STRIP_ROWS * sizeof(uint16_t),
                                MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(dma_strip, ESP_ERR_NO_MEM, TAG, "DMA strip");
    /* Optional PSRAM history reduces shared SPI traffic while leaving scarce
     * internal DMA memory at one strip. A missing PSRAM history is safe: every
     * strip is then sent on every present. */
    last_presented = heap_caps_malloc(NATIVE_WIDTH * NATIVE_HEIGHT * sizeof(uint16_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!last_presented) ESP_LOGW(TAG, "PSRAM display history unavailable; full refresh mode");

    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_SDA,
        .scl_io_num = PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &i2c_bus), TAG, "I2C bus");
    i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CH32_ADDR,
        .scl_speed_hz = 400000
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_bus, &device_config, &ch32_dev),
                        TAG, "CH32 device");
    bool reset_used = false;
    esp_err_t probe = probe_onboard("CH32", CH32_ADDR, &reset_used);
    if (probe != ESP_OK) return probe;
    /* CH32 direction bit 1 means output. Only reset and amplifier pins are
     * outputs; RTC_INT and exposed EXIO pins stay inputs. Amplifier stays off. */
    ESP_RETURN_ON_ERROR(ch32_write(CH32_DIRECTION, 0x0B), TAG, "CH32 direction");
    ESP_RETURN_ON_ERROR(ch32_write(CH32_OUTPUT, 0x00), TAG, "reset assert");
    ESP_RETURN_ON_ERROR(ch32_write(CH32_PWM, 0), TAG, "backlight off");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_RETURN_ON_ERROR(ch32_write(CH32_OUTPUT, 0x03), TAG, "reset release");
    vTaskDelay(pdMS_TO_TICKS(200));

    device_config.device_address = TOUCH_ADDR;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_bus, &device_config, &touch_dev),
                        TAG, "touch device");
    probe = probe_onboard("CST3530", TOUCH_ADDR, &reset_used);
    if (probe != ESP_OK) return probe;
    const gpio_config_t touch_gpio = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE
    };
    ESP_RETURN_ON_ERROR(gpio_config(&touch_gpio), TAG, "touch interrupt pin");

    /* SD powers up in native mode. Both chip selects must be high before bus
     * activity; negotiate SD SPI mode before sending display commands. */
    const gpio_config_t cs_gpio = {
        .pin_bit_mask = (1ULL << PIN_LCD_CS) | (1ULL << PIN_SD_CS),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE
    };
    ESP_RETURN_ON_ERROR(gpio_config(&cs_gpio), TAG, "SPI chip selects");
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_LCD_CS, 1), TAG, "LCD CS idle");
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_SD_CS, 1), TAG, "SD CS idle");
    const spi_bus_config_t spi_config = {
        .sclk_io_num = PIN_SPI_CLK,
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = NATIVE_WIDTH * STRIP_ROWS * sizeof(uint16_t)
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &spi_config, SPI_DMA_CH_AUTO), TAG, "SPI bus");
    sd_status = mount_sd_at_boot();
    if (sd_status != ESP_OK) {
        ESP_LOGW(TAG, "SD unavailable (%s); insert FAT32 card before reboot", esp_err_to_name(sd_status));
    }

    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = PIN_LCD_DC,
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = 80000000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 1,
        .on_color_trans_done = lcd_transfer_done,
        .user_ctx = transfer_done
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                               &io_config, &panel_io), TAG, "LCD SPI device");
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel), TAG, "ST7789");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "LCD init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), TAG, "LCD inversion");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "LCD enable");
    /* Backlight remains dark until the application has presented its first
     * complete frame. This avoids exposing uninitialized panel RAM. */
    return ESP_OK;
}

esp_err_t warhog_board_init(void)
{
    if (!init_attempted) {
        init_attempted = true;
        init_status = board_start();
    }
    return init_status;
}

static esp_err_t set_backlight(uint8_t percent)
{
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    esp_err_t result = ch32_write(CH32_PWM, (uint8_t)((percent * 255U) / 100U));
    xSemaphoreGive(i2c_mutex);
    return result;
}

/* The panel and its single DMA strip can be used again after a late callback.
 * Poll under the same mutex as submission so exactly one caller consumes it. */
static esp_err_t lock_display(void)
{
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(present_mutex, pdMS_TO_TICKS(250)) != pdTRUE) return ESP_ERR_TIMEOUT;
    if (awaiting_lcd_completion) {
        if (xSemaphoreTake(transfer_done, 0) != pdTRUE) {
            xSemaphoreGive(present_mutex);
            return ESP_ERR_TIMEOUT;
        }
        awaiting_lcd_completion = false;
    }
    return ESP_OK;
}

esp_err_t warhog_board_set_brightness(uint8_t percent)
{
    esp_err_t result = lock_display();
    if (result != ESP_OK) return result;
    if (percent == 0) {
        result = set_backlight(0);
        if (result == ESP_OK) {
            /* A failed transfer may still have reached the panel. A subsequent
             * wake must send SLPOUT in either case. SLPIN preserves frame RAM. */
            panel_may_be_asleep = true;
            result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_SLPIN, NULL, 0);
            vTaskDelay(pdMS_TO_TICKS(5) + 1);
        }
    } else {
        if (panel_may_be_asleep) {
            result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_SLPOUT, NULL, 0);
            /* Allow the panel to stabilize before lighting it or attempting
             * another sleep. No shared I2C lock is held during this delay. */
            vTaskDelay(pdMS_TO_TICKS(120) + 1);
            if (result == ESP_OK) panel_may_be_asleep = false;
        }
        if (result == ESP_OK) result = set_backlight(percent > 100 ? 100 : percent);
    }
    xSemaphoreGive(present_mutex);
    return result;
}

/* A portrait strip covers STRIP_ROWS consecutive pixels in each landscape row. */
static bool strip_row_matches(const uint16_t *frame, unsigned strip_y, unsigned logical_y)
{
    const size_t offset = logical_y * WARHOG_SCREEN_WIDTH + strip_y;
    return memcmp(frame + offset, last_presented + offset, STRIP_ROWS * sizeof(uint16_t)) == 0;
}

static esp_err_t present_rows(const uint16_t *rgb565, unsigned first_row, unsigned end_row)
{
    for (unsigned y = 0; y < NATIVE_HEIGHT; y += STRIP_ROWS) {
        const uint16_t strip_bit = (uint16_t)(1U << (y / STRIP_ROWS));
        unsigned top = first_row, bottom = end_row;
        if (last_presented && (valid_strip_mask & strip_bit)) {
            while (top < bottom && strip_row_matches(rgb565, y, top))
                ++top;
            if (top == bottom)
                continue;
            while (bottom > top + 1 && strip_row_matches(rgb565, y, bottom - 1))
                --bottom;
        }
        /* Rotate only the changed span. Physical (px,py) maps to logical
         * (py,239-px), so the bottom logical row is first in the DMA window. */
        const unsigned span = bottom - top;
        for (unsigned logical_y = top; logical_y < bottom; ++logical_y) {
            const uint16_t *src = rgb565 + logical_y * WARHOG_SCREEN_WIDTH + y;
            for (unsigned row = 0; row < STRIP_ROWS; ++row) {
                const uint16_t pixel = src[row];
                dma_strip[row * span + (bottom - 1 - logical_y)] = (uint16_t)((pixel << 8) | (pixel >> 8));
            }
        }
        esp_err_t result = esp_lcd_panel_draw_bitmap(panel, NATIVE_WIDTH - bottom, y,
                                                     NATIVE_WIDTH - top, y + STRIP_ROWS, dma_strip);
        if (result != ESP_OK) {
            /* The panel contents are uncertain after a failed submission.
             * Redraw this whole strip even if the caller changes the frame again. */
            valid_strip_mask &= (uint16_t)~strip_bit;
            return result;
        }
        if (xSemaphoreTake(transfer_done, pdMS_TO_TICKS(250)) != pdTRUE) {
            /* DMA still owns the strip. The caller may reuse the source frame,
             * so repaint this strip from the next frame once the callback arrives. */
            awaiting_lcd_completion = true;
            valid_strip_mask &= (uint16_t)~strip_bit;
            return ESP_ERR_TIMEOUT;
        }
        if (last_presented) {
            /* Keep history in the source layout so a clean row needs no rotation. */
            for (unsigned row = top; row < bottom; ++row) {
                const size_t offset = row * WARHOG_SCREEN_WIDTH + y;
                memcpy(last_presented + offset, rgb565 + offset, STRIP_ROWS * sizeof(uint16_t));
            }
            valid_strip_mask |= strip_bit;
        }
    }
    return ESP_OK;
}

esp_err_t warhog_board_present(const uint16_t *rgb565)
{
    if (!rgb565) return ESP_ERR_INVALID_ARG;
    esp_err_t result = lock_display();
    if (result != ESP_OK) return result;
    enum { all_strips = (1U << (NATIVE_HEIGHT / STRIP_ROWS)) - 1, band_rows = 16 };
    _Static_assert(WARHOG_SCREEN_HEIGHT % band_rows == 0, "compare complete row bands");
    if (!last_presented || valid_strip_mask != all_strips) {
        /* Missing or uncertain history requires a complete pass to restore it. */
        result = present_rows(rgb565, 0, WARHOG_SCREEN_HEIGHT);
    } else {
        /* Compare contiguous PSRAM in landscape order. A clean band between
         * two changed regions can stay on the panel; join adjacent dirty bands
         * so full-screen repaints still use one transfer per portrait strip. */
        unsigned first = 0;
        for (unsigned row = 0; row < WARHOG_SCREEN_HEIGHT; row += band_rows) {
            const size_t offset = row * WARHOG_SCREEN_WIDTH;
            if (memcmp(rgb565 + offset, last_presented + offset,
                       band_rows * WARHOG_SCREEN_WIDTH * sizeof(uint16_t)) != 0)
                continue;
            if (first < row) {
                result = present_rows(rgb565, first, row);
                if (result != ESP_OK) break;
            }
            first = row + band_rows;
        }
        if (result == ESP_OK && first < WARHOG_SCREEN_HEIGHT)
            result = present_rows(rgb565, first, WARHOG_SCREEN_HEIGHT);
    }
    xSemaphoreGive(present_mutex);
    return result;
}

esp_err_t warhog_board_present_live(warhog_row_source_t source, void *context,
                                    unsigned first_row, unsigned end_row)
{
    if (!source || first_row >= end_row || end_row > WARHOG_SCREEN_HEIGHT) return ESP_ERR_INVALID_ARG;
    esp_err_t result = lock_display();
    if (result != ESP_OK) return result;
    /* One transfer buffer holds this many landscape rows. */
    enum { live_rows = NATIVE_WIDTH * STRIP_ROWS / WARHOG_SCREEN_WIDTH };
    /* The history describes none of what follows, so the next page is sent whole. */
    valid_strip_mask = 0;
    /* Exchange the controller's axes and mirror its short one. Memory then fills
     * in landscape row order: physical (px,py) still shows logical (py,239-px). */
    result = esp_lcd_panel_swap_xy(panel, true);
    if (result == ESP_OK) result = esp_lcd_panel_mirror(panel, true, false);
    /* One window over the rows. The first transfer starts at its corner and the
     * rest go on from where the one before stopped, so none names the window again. */
    const uint8_t columns[] = {0, 0, (WARHOG_SCREEN_WIDTH - 1) >> 8, (WARHOG_SCREEN_WIDTH - 1) & 0xff};
    const uint8_t rows[] = {(uint8_t)(first_row >> 8), (uint8_t)first_row,
                            (uint8_t)((end_row - 1) >> 8), (uint8_t)(end_row - 1)};
    if (result == ESP_OK) result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_CASET, columns, sizeof(columns));
    if (result == ESP_OK) result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_RASET, rows, sizeof(rows));
    int write = LCD_CMD_RAMWR;
    for (unsigned row = first_row; result == ESP_OK && row < end_row;) {
        const unsigned count = end_row - row < live_rows ? end_row - row : live_rows;
        for (unsigned i = 0; i < count; ++i)
            source(context, row + i, dma_strip + i * WARHOG_SCREEN_WIDTH);
        result = esp_lcd_panel_io_tx_color(panel_io, write, dma_strip,
                                           count * WARHOG_SCREEN_WIDTH * sizeof(uint16_t));
        if (result == ESP_OK && xSemaphoreTake(transfer_done, pdMS_TO_TICKS(250)) != pdTRUE) {
            /* DMA still owns the buffer. The next transfer waits for its callback. */
            awaiting_lcd_completion = true;
            result = ESP_ERR_TIMEOUT;
        }
        write = LCD_CMD_RAMWRC;
        row += count;
    }
    /* Leave the controller as the page's transfers expect it, whatever happened. */
    const esp_err_t straight = esp_lcd_panel_swap_xy(panel, false);
    const esp_err_t unmirrored = esp_lcd_panel_mirror(panel, false, false);
    if (result == ESP_OK) result = straight != ESP_OK ? straight : unmirrored;
    xSemaphoreGive(present_mutex);
    return result;
}

esp_err_t warhog_board_touch_read(warhog_touch_t *sample)
{
    if (!sample) return ESP_ERR_INVALID_ARG;
    *sample = (warhog_touch_t){0};
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return ESP_ERR_TIMEOUT;
    const uint8_t data_register[] = {0xD0, 0x07, 0x00, 0x00};
    const uint8_t end_read[] = {0xD0, 0x00, 0x02, 0xAB};
    uint8_t data[9] = {0};
    /* Match the vendor's four-byte register pointer and separate receive. */
    esp_err_t result = i2c_master_transmit(touch_dev, data_register, sizeof(data_register), I2C_TIMEOUT_MS);
    if (result == ESP_OK) result = i2c_master_receive(touch_dev, data, sizeof(data), I2C_TIMEOUT_MS);
    esp_err_t ack = i2c_master_transmit(touch_dev, end_read, sizeof(end_read), I2C_TIMEOUT_MS);
    xSemaphoreGive(i2c_mutex);
    if (result != ESP_OK) return result;
    if (ack != ESP_OK) return ack;
    const unsigned points = data[3] & 0x0F;
    if (points > 5) return ESP_ERR_INVALID_RESPONSE;
    if (points > 1) {
        /* The first point can lift while another finger is still down. */
        sample->contacts = (uint8_t)points;
        return ESP_OK;
    }
    const unsigned event = data[8] >> 4;
    if (points == 0 || event == 0) return ESP_OK;
    if (event > 2) return ESP_ERR_INVALID_RESPONSE; /* Only press and hold are active. */
    const unsigned native_x = data[4] | ((data[7] & 0x0F) << 8);
    const unsigned native_y = data[5] | ((data[7] & 0xF0) << 4);
    /* A bad active contact is a missed sample. Reporting release here would
     * dispatch the pending tap while the finger is still on the panel. */
    if (native_x >= NATIVE_WIDTH || native_y >= NATIVE_HEIGHT) return ESP_ERR_INVALID_RESPONSE;
    sample->contacts = 1;
    sample->x = native_y;
    sample->y = WARHOG_SCREEN_HEIGHT - 1U - native_x;
    return ESP_OK;
}

esp_err_t warhog_board_sd_mount(void) { return sd_status; }
bool warhog_board_sd_ready(void) { return sd_status == ESP_OK && sd_card != NULL; }

esp_err_t warhog_board_sample_pose(uint64_t now_ms, warhog_pose_t *pose)
{
    if (!pose) return ESP_ERR_INVALID_ARG;
    *pose = (warhog_pose_t){0};
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    return qmi8658_sample(i2c_bus, i2c_mutex, now_ms, pose);
}

esp_err_t warhog_board_stop_pose(void)
{
    return qmi8658_stop(i2c_mutex);
}

bool warhog_board_pose_bias(float degrees_per_second[3])
{
    return degrees_per_second && qmi8658_bias(degrees_per_second);
}

void warhog_board_set_pose_bias(const float degrees_per_second[3])
{
    if (degrees_per_second) qmi8658_set_bias(degrees_per_second);
}

esp_err_t warhog_board_gps_uart_init(uint32_t baud)
{
    if (baud < 1200 || baud > 921600) return ESP_ERR_INVALID_ARG;
    if (uart_ready) return warhog_board_gps_uart_set_baud(baud);
    const uart_config_t config = {
        .baud_rate = (int)baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT
    };
    ESP_RETURN_ON_ERROR(uart_param_config(UART_NUM_1, &config), TAG, "GPS UART configuration");
    ESP_RETURN_ON_ERROR(uart_set_pin(UART_NUM_1, PIN_GPS_TX, PIN_GPS_RX,
                                   UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), TAG, "GPS pins");
    ESP_RETURN_ON_ERROR(gpio_set_pull_mode(PIN_GPS_RX, GPIO_PULLUP_ONLY), TAG, "GPS RX pullup");
    ESP_RETURN_ON_ERROR(uart_driver_install(UART_NUM_1, 4096, 0, GPS_UART_EVENT_COUNT,
                                           &gps_uart_events, 0), TAG, "GPS UART driver");
    uart_ready = true;
    return ESP_OK;
}

esp_err_t warhog_board_gps_uart_set_baud(uint32_t baud)
{
    if (!uart_ready) return ESP_ERR_INVALID_STATE;
    if (baud < 1200 || baud > 921600) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(uart_set_baudrate(UART_NUM_1, baud), TAG, "GPS baud");
    xQueueReset(gps_uart_events);
    return uart_flush_input(UART_NUM_1);
}

static bool gps_uart_stream_lost(void)
{
    /* A saturated event queue may have dropped the error notification itself.
     * Bound this drain even if noisy input keeps generating interrupts. */
    bool lost = uxQueueMessagesWaiting(gps_uart_events) >= GPS_UART_EVENT_COUNT;
    uart_event_t event;
    for (unsigned i = 0; i < GPS_UART_EVENT_COUNT; ++i) {
        if (xQueueReceive(gps_uart_events, &event, 0) != pdTRUE) break;
        if (event.type == UART_FIFO_OVF || event.type == UART_BUFFER_FULL ||
            event.type == UART_FRAME_ERR || event.type == UART_PARITY_ERR ||
            event.type == UART_BREAK) lost = true;
    }
    return lost;
}

static int gps_uart_discard(void)
{
    /* Clear queued events before the flush: an error on new bytes arriving
     * after it re-enables RX must survive until the next read. The SDK's flush
     * clears its ring buffer, FIFO and buffer-full latch. */
    xQueueReset(gps_uart_events);
    const esp_err_t result = uart_flush_input(UART_NUM_1);
    return result == ESP_OK ? WARHOG_GPS_STREAM_LOST : WARHOG_GPS_READ_ERROR;
}

int warhog_board_gps_uart_read(uint8_t *data, size_t capacity, uint32_t timeout_ms)
{
    if (!uart_ready || !gps_uart_events || !data || capacity == 0 || capacity > INT_MAX)
        return WARHOG_GPS_READ_ERROR;
    if (timeout_ms > 1000) timeout_ms = 1000;
    if (gps_uart_stream_lost()) return gps_uart_discard();
    const int count = uart_read_bytes(UART_NUM_1, data, (uint32_t)capacity, pdMS_TO_TICKS(timeout_ms));
    /* Errors can occur during the blocking read. Do not publish that chunk. */
    if (gps_uart_stream_lost()) return gps_uart_discard();
    return count;
}

esp_err_t warhog_board_gps_uart_write(const uint8_t *data, size_t size)
{
    if (!uart_ready) return ESP_ERR_INVALID_STATE;
    if (!data || size == 0 || size > INT_MAX) return ESP_ERR_INVALID_ARG;
    return uart_write_bytes(UART_NUM_1, data, size) == (int)size ? ESP_OK : ESP_FAIL;
}

esp_err_t warhog_board_gps_ddc_init(uint8_t address)
{
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    /* The factory M8U address does not collide with any onboard peripheral. */
    if (address != 0x42) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return ESP_ERR_TIMEOUT;
    esp_err_t result = i2c_master_probe(i2c_bus, address, I2C_TIMEOUT_MS);
    if (result == ESP_OK && !gps_ddc_dev) {
        const i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = address,
            .scl_speed_hz = 100000
        };
        result = i2c_master_bus_add_device(i2c_bus, &config, &gps_ddc_dev);
    }
    xSemaphoreGive(i2c_mutex);
    return result;
}

int warhog_board_gps_ddc_read(uint8_t *data, size_t capacity)
{
    if (!gps_ddc_dev || !data || capacity == 0) return WARHOG_GPS_READ_ERROR;
    /* A touch/backlight owner can occupy the bus without losing GPS bytes. */
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return 0;
    const uint8_t available_register = 0xFD, stream_register = 0xFF;
    uint8_t available[2];
    esp_err_t result = i2c_master_transmit_receive(gps_ddc_dev, &available_register, 1,
                                                available, 2, I2C_TIMEOUT_MS);
    size_t count = 0;
    if (result == ESP_OK) {
        count = ((size_t)available[0] << 8) | available[1];
        if (count == 0xFFFF) { count = 0; result = ESP_FAIL; }
        if (count > capacity) count = capacity;
        if (count > WARHOG_GPS_DDC_CHUNK) count = WARHOG_GPS_DDC_CHUNK;
        if (count) result = i2c_master_transmit_receive(gps_ddc_dev, &stream_register, 1,
                                                     data, count, I2C_TIMEOUT_MS);
    }
    xSemaphoreGive(i2c_mutex);
    return result == ESP_OK ? (int)count : WARHOG_GPS_READ_ERROR;
}

esp_err_t warhog_board_gps_ddc_write(const uint8_t *data, size_t size)
{
    if (!gps_ddc_dev) return ESP_ERR_INVALID_STATE;
    /* A single byte selects a read register. Two or more are raw stream data. */
    if (!data || size < 2 || size > WARHOG_GPS_DDC_CHUNK) return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return ESP_ERR_TIMEOUT;
    esp_err_t result = i2c_master_transmit(gps_ddc_dev, data, size, I2C_TIMEOUT_MS);
    xSemaphoreGive(i2c_mutex);
    return result;
}
