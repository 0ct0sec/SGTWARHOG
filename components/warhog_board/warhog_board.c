/* SPDX-FileCopyrightText: 2015-2024 Espressif Systems (Shanghai) CO LTD
 * SPDX-FileCopyrightText: 2025 Waveshare
 * SPDX-License-Identifier: Apache-2.0
 * Board wiring and CH32/CST3530 register protocol adapted from Waveshare's
 * ESP32-C5-Touch-LCD-2.8 examples. See THIRD_PARTY.md for pinned sources.
 * The SD card retry is from WardriveESP, Copyright (c) 2026 RocketGod, MIT; its
 * notice is in LICENSE-WS-C5-35.
 */
#include "warhog_board.h"
#include "board_config.h"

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
#if CONFIG_WARHOG_BOARD_WS_C5_35
#include "lc76g.h"
#endif

enum {
    /* A strip is this many drawn columns, which lie across the portrait glass. */
    STRIP_COUNT = WARHOG_SCREEN_WIDTH / STRIP_ROWS,
    STRIP_PIXELS = NATIVE_WIDTH * STRIP_ROWS * SCALE_COLUMNS_OUT / SCALE_COLUMNS_IN,
    I2C_TIMEOUT_MS = 30, BOOT_PROBE_ATTEMPTS = 16, BOOT_PROBE_DELAY_MS = 100
};
_Static_assert(WARHOG_SCREEN_WIDTH % STRIP_ROWS == 0 && STRIP_COUNT <= 32, "one mask bit for each strip");
_Static_assert(STRIP_ROWS % SCALE_COLUMNS_IN == 0 && BAND_ROWS % SCALE_ROWS_IN == 0, "strips and bands hold whole blocks");
_Static_assert(WARHOG_SCREEN_WIDTH * SCALE_COLUMNS_OUT == NATIVE_HEIGHT * SCALE_COLUMNS_IN &&
               WARHOG_SCREEN_HEIGHT * SCALE_ROWS_OUT == NATIVE_WIDTH * SCALE_ROWS_IN, "the picture fills the glass");

static const char *TAG = "warhog_board";
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t ch32_dev, touch_dev;
#if CONFIG_WARHOG_BOARD_WS_C5_35
static i2c_master_dev_handle_t pmic_dev; /* NULL when the power chip did not answer. */
#endif
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t panel_io;
static SemaphoreHandle_t present_mutex, transfer_done, i2c_mutex;
static uint16_t *dma_strip;
static uint16_t *last_presented;
static uint32_t valid_strip_mask;
static bool panel_may_be_asleep, awaiting_lcd_completion, first_light_done;
static sdmmc_card_t *sd_card;
static esp_err_t sd_status = ESP_ERR_INVALID_STATE;
static esp_err_t init_status = ESP_ERR_INVALID_STATE;
static bool init_attempted;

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

#if CONFIG_WARHOG_BOARD_WS_C5_35
    esp_err_t result = pmic_dev ? ws35_read_battery_mv(pmic_dev, millivolts) : ESP_ERR_NOT_FOUND;
    xSemaphoreGive(i2c_mutex);
#else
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
#endif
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
    host.max_freq_khz = SD_MAX_KHZ;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI2_HOST;
    slot.gpio_cs = PIN_SD_CS;
    const esp_vfs_fat_sdmmc_mount_config_t config = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024
    };
    esp_err_t result;
    for (unsigned attempt = 1;; ++attempt) {
        result = esp_vfs_fat_sdspi_mount(WARHOG_SD_MOUNT_POINT, &host, &slot,
                                         &config, &sd_card);
        if (result == ESP_OK) {
            if (attempt > 1) ESP_LOGW(TAG, "SD mounted on try %u", attempt);
            return result;
        }
#if CONFIG_WARHOG_BOARD_WS_C5_35
        /* A failed mount leaves the card's select floating on the display's bus. */
        gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
        gpio_set_level(PIN_SD_CS, 1);
#endif
        if (attempt >= SD_MOUNT_TRIES) return result;
        ESP_LOGW(TAG, "SD mount try %u: %s", attempt, esp_err_to_name(result));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}

static esp_err_t board_start(void)
{
    present_mutex = xSemaphoreCreateMutex();
    transfer_done = xSemaphoreCreateBinary();
    i2c_mutex = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(present_mutex && transfer_done && i2c_mutex,
                        ESP_ERR_NO_MEM, TAG, "semaphores");
    dma_strip = heap_caps_malloc(STRIP_PIXELS * sizeof(uint16_t),
                                MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(dma_strip, ESP_ERR_NO_MEM, TAG, "DMA strip");
    /* Optional PSRAM history reduces shared SPI traffic while leaving scarce
     * internal DMA memory at one strip. A missing PSRAM history is safe: every
     * strip is then sent on every present. */
    last_presented = heap_caps_malloc(WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT * sizeof(uint16_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!last_presented) ESP_LOGW(TAG, "PSRAM display history unavailable; full refresh mode");

#if CONFIG_WARHOG_BOARD_WS_C5_35
    const int clocks = ws35_free_i2c_lines();
    if (clocks < 0) ESP_LOGE(TAG, "I2C data line held low");
    else if (clocks) ESP_LOGW(TAG, "I2C data line was held low, freed after %d clocks", clocks);
#endif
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
        .scl_speed_hz = BOARD_I2C_HZ
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_bus, &device_config, &ch32_dev),
                        TAG, "CH32 device");
    bool reset_used = false;
    esp_err_t probe = probe_onboard("CH32", CH32_ADDR, &reset_used);
    if (probe != ESP_OK) return probe;
#if CONFIG_WARHOG_BOARD_WS_C5_35
    ESP_RETURN_ON_ERROR(ws35_start_expander(ch32_dev), TAG, "expander start");
#else
    /* CH32 direction bit 1 means output. Only reset and amplifier pins are
     * outputs; RTC_INT and exposed EXIO pins stay inputs. Amplifier stays off. */
    ESP_RETURN_ON_ERROR(ch32_write(CH32_DIRECTION, 0x0B), TAG, "CH32 direction");
    ESP_RETURN_ON_ERROR(ch32_write(CH32_OUTPUT, 0x00), TAG, "reset assert");
    ESP_RETURN_ON_ERROR(ch32_write(CH32_PWM, 0), TAG, "backlight off");
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_RETURN_ON_ERROR(ch32_write(CH32_OUTPUT, 0x03), TAG, "reset release");
    vTaskDelay(pdMS_TO_TICKS(200));
#endif

    device_config.device_address = TOUCH_ADDR;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_bus, &device_config, &touch_dev),
                        TAG, "touch device");
    probe = probe_onboard("touch", TOUCH_ADDR, &reset_used);
    if (probe != ESP_OK) return probe;
#if CONFIG_WARHOG_BOARD_WS_C5_35
    ESP_RETURN_ON_ERROR(ws35_start_touch(touch_dev), TAG, "touch start");
    /* Without the power chip there is no battery reading; everything else works. */
    device_config.device_address = PMIC_ADDR;
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(i2c_bus, &device_config, &pmic_dev),
                        TAG, "power chip device");
    const esp_err_t battery = ws35_start_battery(pmic_dev);
    if (battery != ESP_OK) {
        ESP_LOGW(TAG, "battery readings unavailable (%s)", esp_err_to_name(battery));
        i2c_master_bus_rm_device(pmic_dev);
        pmic_dev = NULL;
    }
#else
    const gpio_config_t touch_gpio = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE
    };
    ESP_RETURN_ON_ERROR(gpio_config(&touch_gpio), TAG, "touch interrupt pin");
#endif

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
        .max_transfer_sz = STRIP_PIXELS * sizeof(uint16_t)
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
#if CONFIG_WARHOG_BOARD_WS_C5_35
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
#else
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
#endif
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(panel_io, &panel_config, &panel), TAG, "ST7789");
#if CONFIG_WARHOG_BOARD_WS_C5_35
    ESP_RETURN_ON_ERROR(ws35_start_panel(panel_io), TAG, "ST7796 init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, PANEL_MIRROR_X, false), TAG, "LCD direction");
#else
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "LCD init");
#endif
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
        if (result == ESP_OK && !first_light_done) {
            first_light_done = true;
            vTaskDelay(pdMS_TO_TICKS(FIRST_LIGHT_DELAY_MS));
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

/* Fill the DMA strip with drawn columns `x` onward of rows `top` up to `end`. */
static void rotate_strip(const uint16_t *frame, unsigned x, unsigned top, unsigned end)
{
#if CONFIG_WARHOG_BOARD_WS_C5_35
    const unsigned span = (end - top) / SCALE_ROWS_IN * SCALE_ROWS_OUT;
    unsigned last = span - 1;
    for (unsigned row = top; row < end; row += SCALE_ROWS_IN, last -= SCALE_ROWS_OUT) {
        const uint16_t *first = frame + row * WARHOG_SCREEN_WIDTH + x;
        const uint16_t *const rows[] = {first, first + WARHOG_SCREEN_WIDTH, first + 2 * WARHOG_SCREEN_WIDTH};
        uint16_t *out = dma_strip + last;
        for (unsigned column = 0; column < STRIP_ROWS; column += SCALE_COLUMNS_IN) {
            uint16_t block[SCALE_ROWS_OUT][SCALE_COLUMNS_OUT];
            scale_block(rows, column, block[0], SCALE_COLUMNS_OUT);
            for (unsigned shown = 0; shown < SCALE_COLUMNS_OUT; ++shown, out += span)
                for (unsigned i = 0; i < SCALE_ROWS_OUT; ++i) out[-(int)i] = block[i][shown];
        }
    }
#else
    const unsigned span = end - top;
    for (unsigned logical_y = top; logical_y < end; ++logical_y) {
        const uint16_t *src = frame + logical_y * WARHOG_SCREEN_WIDTH + x;
        for (unsigned row = 0; row < STRIP_ROWS; ++row) {
            const uint16_t pixel = src[row];
            dma_strip[row * span + (end - 1 - logical_y)] = (uint16_t)((pixel << 8) | (pixel >> 8));
        }
    }
#endif
}

static esp_err_t present_rows(const uint16_t *rgb565, unsigned first_row, unsigned end_row)
{
    for (unsigned y = 0; y < WARHOG_SCREEN_WIDTH; y += STRIP_ROWS) {
        const uint32_t strip_bit = UINT32_C(1) << (y / STRIP_ROWS);
        unsigned top = first_row, bottom = end_row;
        if (last_presented && (valid_strip_mask & strip_bit)) {
            while (top < bottom && strip_row_matches(rgb565, y, top))
                ++top;
            if (top == bottom)
                continue;
            while (bottom > top + 1 && strip_row_matches(rgb565, y, bottom - 1))
                --bottom;
        }
        /* Widen the changed span to whole blocks and rotate only that. Physical
         * (px,py) maps to shown (py,width-1-px), so the bottom row is first in the
         * DMA window. */
        const unsigned block_top = top - top % SCALE_ROWS_IN;
        const unsigned block_end = (bottom + SCALE_ROWS_IN - 1) / SCALE_ROWS_IN * SCALE_ROWS_IN;
        const unsigned shown_top = block_top * SCALE_ROWS_OUT / SCALE_ROWS_IN;
        const unsigned shown_end = block_end * SCALE_ROWS_OUT / SCALE_ROWS_IN;
        const unsigned shown_y = y * SCALE_COLUMNS_OUT / SCALE_COLUMNS_IN;
        rotate_strip(rgb565, y, block_top, block_end);
        esp_err_t result = esp_lcd_panel_draw_bitmap(panel, NATIVE_WIDTH - shown_end, shown_y,
                                                     NATIVE_WIDTH - shown_top,
                                                     shown_y + STRIP_ROWS * SCALE_COLUMNS_OUT / SCALE_COLUMNS_IN,
                                                     dma_strip);
        if (result != ESP_OK) {
            /* The panel contents are uncertain after a failed submission.
             * Redraw this whole strip even if the caller changes the frame again. */
            valid_strip_mask &= ~strip_bit;
            return result;
        }
        if (xSemaphoreTake(transfer_done, pdMS_TO_TICKS(250)) != pdTRUE) {
            /* DMA still owns the strip. The caller may reuse the source frame,
             * so repaint this strip from the next frame once the callback arrives. */
            awaiting_lcd_completion = true;
            valid_strip_mask &= ~strip_bit;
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
    const uint32_t all_strips = UINT32_MAX >> (32 - STRIP_COUNT);
    _Static_assert(WARHOG_SCREEN_HEIGHT % BAND_ROWS == 0, "compare complete row bands");
    if (!last_presented || valid_strip_mask != all_strips) {
        /* Missing or uncertain history requires a complete pass to restore it. */
        result = present_rows(rgb565, 0, WARHOG_SCREEN_HEIGHT);
    } else {
        /* Compare contiguous PSRAM in landscape order. A clean band between
         * two changed regions can stay on the panel; join adjacent dirty bands
         * so full-screen repaints still use one transfer per portrait strip. */
        unsigned first = 0;
        for (unsigned row = 0; row < WARHOG_SCREEN_HEIGHT; row += BAND_ROWS) {
            const size_t offset = row * WARHOG_SCREEN_WIDTH;
            if (memcmp(rgb565 + offset, last_presented + offset,
                       BAND_ROWS * WARHOG_SCREEN_WIDTH * sizeof(uint16_t)) != 0)
                continue;
            if (first < row) {
                result = present_rows(rgb565, first, row);
                if (result != ESP_OK) break;
            }
            first = row + BAND_ROWS;
        }
        if (result == ESP_OK && first < WARHOG_SCREEN_HEIGHT)
            result = present_rows(rgb565, first, WARHOG_SCREEN_HEIGHT);
    }
    xSemaphoreGive(present_mutex);
    return result;
}

#if CONFIG_WARHOG_BOARD_WS_C5_35
/* One block row in landscape order. `drawn` has room for its three drawn rows. */
static void fill_live_block(warhog_row_source_t source, void *context, unsigned row,
                            uint16_t *out, uint16_t *drawn)
{
    const uint16_t *const rows[] = {drawn, drawn + WARHOG_SCREEN_WIDTH, drawn + 2 * WARHOG_SCREEN_WIDTH};
    for (unsigned i = 0; i < SCALE_ROWS_IN; ++i) source(context, row + i, drawn + i * WARHOG_SCREEN_WIDTH);
    for (unsigned i = 0; i < SCALE_ROWS_IN * WARHOG_SCREEN_WIDTH; ++i) drawn[i] = scale_panel_order(drawn[i]);
    for (unsigned column = 0; column < WARHOG_SCREEN_WIDTH; column += SCALE_COLUMNS_IN, out += SCALE_COLUMNS_OUT)
        scale_block(rows, column, out, NATIVE_HEIGHT);
}
#endif

/* Exchange the controller's axes, mirror its short one and open one window, its ends
 * included. Memory then fills in landscape row order: physical (px,py) still shows
 * logical (py,height-1-px). The first transfer starts at the window's corner and the
 * rest go on from where the one before stopped, so none names the window again. */
static esp_err_t open_live_window(unsigned left, unsigned right, unsigned top, unsigned bottom)
{
    const uint8_t columns[] = {(uint8_t)(left >> 8), (uint8_t)left, (uint8_t)(right >> 8), (uint8_t)right};
    const uint8_t rows[] = {(uint8_t)(top >> 8), (uint8_t)top, (uint8_t)(bottom >> 8), (uint8_t)bottom};
    /* The history describes none of what follows, so the next page is sent whole. */
    valid_strip_mask = 0;
    esp_err_t result = esp_lcd_panel_swap_xy(panel, true);
    if (result == ESP_OK) result = esp_lcd_panel_mirror(panel, !PANEL_MIRROR_X, false);
    if (result == ESP_OK) result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_CASET, columns, sizeof(columns));
    if (result == ESP_OK) result = esp_lcd_panel_io_tx_param(panel_io, LCD_CMD_RASET, rows, sizeof(rows));
    return result;
}

/* Leave the controller as the page's transfers expect it, whatever happened. */
static esp_err_t close_live_window(esp_err_t result)
{
    const esp_err_t straight = esp_lcd_panel_swap_xy(panel, false);
    const esp_err_t unmirrored = esp_lcd_panel_mirror(panel, PANEL_MIRROR_X, false);
    if (result == ESP_OK) result = straight != ESP_OK ? straight : unmirrored;
    return result;
}

static esp_err_t finish_live_transfer(void)
{
    if (xSemaphoreTake(transfer_done, pdMS_TO_TICKS(250)) == pdTRUE) return ESP_OK;
    /* DMA still owns the buffer. The next transfer waits for its callback. */
    awaiting_lcd_completion = true;
    return ESP_ERR_TIMEOUT;
}

esp_err_t warhog_board_present_live(warhog_row_source_t source, void *context,
                                    unsigned first_row, unsigned end_row)
{
    if (!source || first_row >= end_row || end_row > WARHOG_SCREEN_HEIGHT) return ESP_ERR_INVALID_ARG;
    esp_err_t result = lock_display();
    if (result != ESP_OK) return result;
    /* Whole blocks only. Then one transfer buffer holds this many drawn rows, and on
     * a scaled panel also the drawn rows of the block at work, behind them. */
    first_row -= first_row % SCALE_ROWS_IN;
    end_row = (end_row + SCALE_ROWS_IN - 1) / SCALE_ROWS_IN * SCALE_ROWS_IN;
#if CONFIG_WARHOG_BOARD_WS_C5_35
    enum { live_blocks = 2, live_rows = live_blocks * SCALE_ROWS_IN,
           live_pixels = live_blocks * SCALE_ROWS_OUT * NATIVE_HEIGHT };
    _Static_assert(live_pixels + SCALE_ROWS_IN * WARHOG_SCREEN_WIDTH <= STRIP_PIXELS, "live rows fit the strip");
#else
    enum { live_rows = STRIP_PIXELS / WARHOG_SCREEN_WIDTH };
#endif
    result = open_live_window(0, NATIVE_HEIGHT - 1, first_row * SCALE_ROWS_OUT / SCALE_ROWS_IN,
                              end_row * SCALE_ROWS_OUT / SCALE_ROWS_IN - 1);
    int write = LCD_CMD_RAMWR;
    for (unsigned row = first_row; result == ESP_OK && row < end_row;) {
        const unsigned count = end_row - row < live_rows ? end_row - row : live_rows;
#if CONFIG_WARHOG_BOARD_WS_C5_35
        for (unsigned i = 0; i < count; i += SCALE_ROWS_IN)
            fill_live_block(source, context, row + i, dma_strip + i / SCALE_ROWS_IN * SCALE_ROWS_OUT * NATIVE_HEIGHT,
                            dma_strip + live_pixels);
#else
        for (unsigned i = 0; i < count; ++i)
            source(context, row + i, dma_strip + i * WARHOG_SCREEN_WIDTH);
#endif
        result = esp_lcd_panel_io_tx_color(panel_io, write, dma_strip, count * SCALE_ROWS_OUT / SCALE_ROWS_IN *
                                                                           NATIVE_HEIGHT * sizeof(uint16_t));
        if (result == ESP_OK) result = finish_live_transfer();
        write = LCD_CMD_RAMWRC;
        row += count;
    }
    result = close_live_window(result);
    xSemaphoreGive(present_mutex);
    return result;
}

#if CONFIG_WARHOG_BOARD_WS_C5_35
enum {
    PICTURE_WIDTH = PICTURE_COLUMNS * SCALE_COLUMNS_OUT / SCALE_COLUMNS_IN,
    PICTURE_LEFT = (NATIVE_HEIGHT - PICTURE_WIDTH) / 2,
    /* Rows in a transfer, as many as the strip holds. Beside FPV's receiver a whole
     * picture went out 25 times a second with 11 and 23 times with 10. */
    PICTURE_ROWS = 11
};
_Static_assert(PICTURE_ROWS * PICTURE_WIDTH <= STRIP_PIXELS, "picture rows fit the strip");
_Static_assert(PICTURE_COLUMNS % SCALE_COLUMNS_IN == 0 &&
               PICTURE_LEFT * SCALE_COLUMNS_IN == (WARHOG_SCREEN_WIDTH - PICTURE_COLUMNS) / 2 * SCALE_COLUMNS_OUT,
               "a picture lies on the same pixels in a frame and alone");

warhog_picture_t warhog_board_picture(void)
{
    return (warhog_picture_t){PICTURE_COLUMNS, PICTURE_WIDTH, NATIVE_WIDTH};
}

esp_err_t warhog_board_present_picture(warhog_row_source_t source, void *context,
                                       unsigned first_row, unsigned end_row)
{
    if (!source || first_row >= end_row || end_row > NATIVE_WIDTH) return ESP_ERR_INVALID_ARG;
    esp_err_t result = lock_display();
    if (result != ESP_OK) return result;
    /* One buffer is filled while the other is sent. Only a picture needs the second. */
    static uint16_t *second;
    if (!second)
        second = heap_caps_malloc(PICTURE_ROWS * PICTURE_WIDTH * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!second) {
        xSemaphoreGive(present_mutex);
        return ESP_ERR_NO_MEM;
    }
    result = open_live_window(PICTURE_LEFT, PICTURE_LEFT + PICTURE_WIDTH - 1, first_row, end_row - 1);
    int write = LCD_CMD_RAMWR;
    bool sending = false;
    uint16_t *buffer = dma_strip;
    for (unsigned row = first_row; result == ESP_OK && row < end_row;) {
        const unsigned count = end_row - row < PICTURE_ROWS ? end_row - row : PICTURE_ROWS;
        for (unsigned i = 0; i < count; ++i) source(context, row + i, buffer + i * PICTURE_WIDTH);
        if (sending) result = finish_live_transfer();
        if (result == ESP_OK)
            result = esp_lcd_panel_io_tx_color(panel_io, write, buffer, count * PICTURE_WIDTH * sizeof(uint16_t));
        sending = result == ESP_OK;
        buffer = buffer == dma_strip ? second : dma_strip;
        write = LCD_CMD_RAMWRC;
        row += count;
    }
    if (sending) result = finish_live_transfer();
    result = close_live_window(result);
    xSemaphoreGive(present_mutex);
    return result;
}
#else
warhog_picture_t warhog_board_picture(void)
{
    return (warhog_picture_t){WARHOG_SCREEN_WIDTH, WARHOG_SCREEN_WIDTH, WARHOG_SCREEN_HEIGHT};
}

esp_err_t warhog_board_present_picture(warhog_row_source_t source, void *context,
                                       unsigned first_row, unsigned end_row)
{
    return warhog_board_present_live(source, context, first_row, end_row);
}
#endif

#if CONFIG_WARHOG_BOARD_WS_C5_35
esp_err_t warhog_board_touch_read(warhog_touch_t *sample)
{
    if (!sample) return ESP_ERR_INVALID_ARG;
    *sample = (warhog_touch_t){0};
    if (init_status != ESP_OK) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(i2c_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return ESP_ERR_TIMEOUT;
    unsigned contacts, native_x, native_y;
    const esp_err_t result = ws35_read_touch(touch_dev, &contacts, &native_x, &native_y);
    xSemaphoreGive(i2c_mutex);
    if (result != ESP_OK) return result;
    sample->contacts = (uint8_t)contacts;
    if (contacts == 1) {
        sample->x = (uint16_t)(native_y * SCALE_COLUMNS_IN / SCALE_COLUMNS_OUT);
        sample->y = (uint16_t)((NATIVE_WIDTH - 1U - native_x) * SCALE_ROWS_IN / SCALE_ROWS_OUT);
    }
    return ESP_OK;
}
#else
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
#endif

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

#if CONFIG_WARHOG_BOARD_WS_C5_35
/* The header's UART does not reach the chip on this board. */
esp_err_t warhog_board_gps_uart_init(uint32_t baud) { (void)baud; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t warhog_board_gps_uart_set_baud(uint32_t baud) { (void)baud; return ESP_ERR_NOT_SUPPORTED; }
int warhog_board_gps_uart_read(uint8_t *data, size_t capacity, uint32_t timeout_ms)
{
    (void)data; (void)capacity; (void)timeout_ms;
    return WARHOG_GPS_READ_ERROR;
}
esp_err_t warhog_board_gps_uart_write(const uint8_t *data, size_t size)
{
    (void)data; (void)size;
    return ESP_ERR_NOT_SUPPORTED;
}

bool warhog_board_gps_is_lc76g(void) { return true; }

esp_err_t warhog_board_gps_ddc_init(uint8_t address)
{
    (void)address; /* The receiver's three addresses are fixed. */
    return init_status == ESP_OK ? lc76g_init(i2c_bus, i2c_mutex) : ESP_ERR_INVALID_STATE;
}

int warhog_board_gps_ddc_read(uint8_t *data, size_t capacity)
{
    return lc76g_read(i2c_mutex, data, capacity);
}

esp_err_t warhog_board_gps_ddc_write(const uint8_t *data, size_t size)
{
    (void)data; (void)size;
    return ESP_ERR_NOT_SUPPORTED;
}
#else
enum { GPS_UART_EVENT_COUNT = 64 };
static bool uart_ready;
static QueueHandle_t gps_uart_events;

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

bool warhog_board_gps_is_lc76g(void) { return false; }

static i2c_master_dev_handle_t gps_ddc_dev;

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
#endif
