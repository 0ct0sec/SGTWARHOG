#pragma once

/* SDK fixtures for board initialization, GPS, display power and battery sensing. */
#include <stdbool.h>
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/* The glass in its native portrait orientation. */
#if CONFIG_WARHOG_BOARD_WS_C5_35
enum { FAKE_PANEL_WIDTH = 320, FAKE_PANEL_HEIGHT = 480 };
#else
enum { FAKE_PANEL_WIDTH = 240, FAKE_PANEL_HEIGHT = 320 };
#endif

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_INVALID_ARG = 2, ESP_ERR_INVALID_STATE = 3,
       ESP_ERR_NO_MEM = 4, ESP_ERR_TIMEOUT = 5, ESP_ERR_NOT_FOUND = 6,
       ESP_ERR_INVALID_RESPONSE = 7, ESP_ERR_NOT_SUPPORTED = 8 };
#define ESP_RETURN_ON_FALSE(check, err, tag, ...) do { (void)(tag); if (!(check)) return err; } while (0)
#define ESP_RETURN_ON_ERROR(expr, tag, ...) do { (void)(tag); esp_err_t e = (expr); if (e != ESP_OK) return e; } while (0)
static inline void fake_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }
#define ESP_LOGW fake_log
#define ESP_LOGI fake_log
#define ESP_LOGE fake_log
static inline const char *esp_err_to_name(esp_err_t err) { (void)err; return "fake"; }

typedef unsigned TickType_t;
typedef int BaseType_t;
typedef void *SemaphoreHandle_t;
typedef void *QueueHandle_t;
enum { pdTRUE = 1, pdFALSE = 0 };
#define pdMS_TO_TICKS(ms) (ms)
static bool fake_mutex_busy, fake_transfer_done;
static unsigned fake_lock_calls, fake_unlock_calls;
/* What a transfer took from its buffer. DMA reads the buffer until the transfer is
 * waited for, so it must hold the same pixels then. */
static const uint8_t *fake_sending;
static size_t fake_sending_bytes;
static uint32_t fake_sending_sum;
static uint32_t fake_buffer_sum(void) {
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < fake_sending_bytes; ++i) sum = (sum ^ fake_sending[i]) * 16777619u;
    return sum;
}
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void) { return (void *)2; }
static inline int xSemaphoreTake(SemaphoreHandle_t m, unsigned ticks) {
    (void)ticks;
    ++fake_lock_calls;
    if (m == (void *)2) {
        const bool ready = fake_transfer_done;
        fake_transfer_done = false;
        if (ready && fake_sending) {
            assert(fake_buffer_sum() == fake_sending_sum);
            fake_sending = NULL;
        }
        return ready;
    }
    return !fake_mutex_busy;
}
static inline void xSemaphoreGive(SemaphoreHandle_t m) { (void)m; ++fake_unlock_calls; }
/* Whether the task that waits for a transfer outranks the one its interrupt found
 * running, and how often the interrupt asked for the switch to it. */
static bool fake_waiter_outranks;
static unsigned fake_isr_yields;
static inline void xSemaphoreGiveFromISR(SemaphoreHandle_t m, BaseType_t *wake) {
    assert(m == (void *)2 && !fake_transfer_done);
    fake_transfer_done = true;
    *wake = fake_waiter_outranks ? pdTRUE : pdFALSE;
}
static inline void portYIELD_FROM_ISR(void) { ++fake_isr_yields; }
static unsigned fake_delayed_ticks;
static inline void vTaskDelay(unsigned ticks) { fake_delayed_ticks += ticks; }
static inline TickType_t xTaskGetTickCount(void) { return fake_delayed_ticks; }

typedef struct { int type; size_t size; bool timeout_flag; } uart_event_t;
enum { UART_DATA, UART_BREAK, UART_BUFFER_FULL, UART_FIFO_OVF, UART_FRAME_ERR, UART_PARITY_ERR };
enum { UART_NUM_1 = 1, UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1,
       UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT, UART_PIN_NO_CHANGE };
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; } uart_config_t;
static uart_event_t fake_events[128];
static unsigned fake_event_count, fake_queue_resets, fake_uart_install_count, fake_uart_queue_capacity;
static unsigned fake_uart_read_count, fake_uart_flush_count, fake_uart_timeout;
static int fake_uart_result = 4, fake_uart_during_read_event = -1, fake_uart_during_flush_event = -1;
static esp_err_t fake_uart_flush_result;
static uint8_t fake_gps_write[128];
static size_t fake_gps_write_size;
static int fake_uart_written;
static inline void fake_push_event(int type) { fake_events[fake_event_count++].type = type; }
static inline unsigned uxQueueMessagesWaiting(QueueHandle_t queue) { (void)queue; return fake_event_count; }
static inline int xQueueReceive(QueueHandle_t queue, uart_event_t *event, unsigned ticks) {
    (void)queue; (void)ticks;
    if (!fake_event_count) return pdFALSE;
    *event = fake_events[0];
    memmove(fake_events, fake_events + 1, (--fake_event_count) * sizeof(*fake_events));
    return pdTRUE;
}
static inline void xQueueReset(QueueHandle_t queue) { (void)queue; fake_event_count = 0; ++fake_queue_resets; }
static inline esp_err_t uart_param_config(int n, const uart_config_t *c) { (void)n; (void)c; return ESP_OK; }
static inline esp_err_t uart_set_pin(int n, int tx, int rx, int rts, int cts) {
    (void)n; (void)tx; (void)rx; (void)rts; (void)cts; return ESP_OK;
}
static inline esp_err_t uart_driver_install(int n, int rx, int tx, int capacity, QueueHandle_t *queue, int flags) {
    (void)n; (void)rx; (void)tx; (void)flags;
    ++fake_uart_install_count; fake_uart_queue_capacity = capacity; *queue = fake_events; return ESP_OK;
}
static inline esp_err_t uart_flush_input(int n) {
    (void)n; ++fake_uart_flush_count;
    if (fake_uart_during_flush_event >= 0) {
        fake_push_event(fake_uart_during_flush_event); fake_uart_during_flush_event = -1;
    }
    return fake_uart_flush_result;
}
static inline esp_err_t uart_set_baudrate(int n, uint32_t baud) { (void)n; (void)baud; return ESP_OK; }
static inline int uart_write_bytes(int port, const void *data, size_t size) {
    assert(port == UART_NUM_1 && size <= sizeof(fake_gps_write));
    memcpy(fake_gps_write, data, size);
    fake_gps_write_size = size;
    return fake_uart_written;
}
static inline int uart_read_bytes(int n, uint8_t *data, uint32_t size, unsigned timeout) {
    (void)n; ++fake_uart_read_count; fake_uart_timeout = timeout;
    if (fake_uart_during_read_event >= 0) {
        fake_push_event(fake_uart_during_read_event); fake_uart_during_read_event = -1;
    }
    int count = fake_uart_result;
    if (count > 0) { if ((uint32_t)count > size) count = (int)size; memset(data, '$', (size_t)count); }
    return count;
}

typedef void *i2c_master_bus_handle_t;
typedef void *i2c_master_dev_handle_t;
enum { I2C_NUM_0, I2C_CLK_SRC_DEFAULT, I2C_ADDR_BIT_LEN_7 };
typedef struct { int i2c_port, sda_io_num, scl_io_num, clk_source, glitch_ignore_cnt;
                 struct { bool enable_internal_pullup; } flags; } i2c_master_bus_config_t;
typedef struct { int dev_addr_length, device_address, scl_speed_hz, scl_wait_us; } i2c_device_config_t;
/* A receiver that a test describes in full, at 0x50, 0x54 and 0x58. */
static esp_err_t (*fake_receiver_write)(int address, const uint8_t *tx, size_t n);
static esp_err_t (*fake_receiver_read)(int address, uint8_t *rx, size_t n);
static bool fake_is_receiver(int address) {
    return fake_receiver_write && (address == 0x50 || address == 0x54 || address == 0x58);
}
static unsigned fake_i2c_probe_count, fake_i2c_add_count, fake_i2c_count_reads, fake_i2c_stream_reads;
static unsigned fake_i2c_init_count, fake_i2c_reset_count, fake_i2c_probe_failures[128];
static esp_err_t fake_i2c_reset_result, fake_i2c_initial_probe_error;
static size_t fake_i2c_stream_size;
static uint16_t fake_i2c_available;
static uint16_t fake_battery_adc[8];
static unsigned fake_battery_reads;
static esp_err_t fake_battery_result;
static uint8_t fake_imu_registers[0x41], fake_imu_fail_write, fake_imu_writes[16][2];
static esp_err_t fake_imu_read_result;
static unsigned fake_imu_write_count, fake_imu_read_count;
static bool fake_imu_torn_read;
static i2c_master_dev_handle_t fake_battery_device;
static esp_err_t fake_i2c_probe_result, fake_i2c_count_result, fake_i2c_stream_result;
static esp_err_t fake_gps_write_result;
static int fake_i2c_speeds[128];
/* Registers by device address, for chips a test describes in full, and the writes
 * made to the I/O expander in order. */
static uint8_t fake_registers[128][256], fake_expander_writes[32][2];
static unsigned fake_expander_write_count, fake_register_reads[128];
static esp_err_t fake_register_result[128];
static bool fake_is_register_device(i2c_master_dev_handle_t d) {
#if CONFIG_WARHOG_BOARD_WS_C5_35
    return d == (void *)0x38 || d == (void *)0x34;
#else
    (void)d;
    return false;
#endif
}
static inline esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t d) { (void)d; return ESP_OK; }
static inline esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *c, i2c_master_bus_handle_t *b) {
    (void)c; ++fake_i2c_init_count; *b = (void *)3; return ESP_OK;
}
static inline esp_err_t i2c_master_bus_reset(i2c_master_bus_handle_t b) {
    (void)b; ++fake_i2c_reset_count; return fake_i2c_reset_result;
}
static inline esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t b, const i2c_device_config_t *c,
                                                i2c_master_dev_handle_t *d) {
    (void)b; ++fake_i2c_add_count;
    fake_i2c_speeds[c->device_address] = c->scl_speed_hz;
#if CONFIG_WARHOG_BOARD_WS_C5_35
    *d = (void *)(intptr_t)c->device_address;
    return ESP_OK;
#endif
    *d = c->device_address == 0x6b ? (void *)0x6b :
         c->device_address == 0x42 ? (void *)0x42 : (void *)4;
    return ESP_OK;
}
static inline esp_err_t i2c_master_probe(i2c_master_bus_handle_t b, uint8_t a, int timeout) {
    (void)b; (void)timeout; ++fake_i2c_probe_count;
    if (a < 128 && fake_i2c_probe_failures[a]) {
        --fake_i2c_probe_failures[a]; return fake_i2c_initial_probe_error;
    }
    return fake_i2c_probe_result;
}
static inline esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t d, const uint8_t *tx,
                         size_t tx_len, uint8_t *rx, size_t rx_len, int timeout) {
    (void)d; (void)tx_len; (void)timeout;
    if (fake_is_register_device(d)) {
        const int address = (int)(intptr_t)d;
        assert(tx_len == 1 && *tx + rx_len <= 256);
        ++fake_register_reads[address];
        memcpy(rx, fake_registers[address] + *tx, rx_len);
        return fake_register_result[address];
    }
    if (d == (void *)0x6b) {
        ++fake_imu_read_count;
        assert(tx_len == 1 && (size_t)*tx + rx_len <= sizeof(fake_imu_registers));
        memcpy(rx, fake_imu_registers + *tx, rx_len);
        if (*tx == 0x30 && rx_len == 3 && fake_imu_torn_read) rx[0]++;
        return fake_imu_read_result;
    }
    if (tx_len == 1 && *tx == 0x06 && rx_len == 2) {
        uint16_t raw = fake_battery_adc[fake_battery_reads++ % 8];
        rx[0] = (uint8_t)raw;
        rx[1] = (uint8_t)(raw >> 8);
        fake_battery_device = d;
        return fake_battery_result;
    }
    if (*tx == 0xFD) {
        ++fake_i2c_count_reads;
        rx[0] = fake_i2c_available >> 8; rx[1] = fake_i2c_available & 255;
        return fake_i2c_count_result;
    }
    ++fake_i2c_stream_reads; fake_i2c_stream_size = rx_len; memset(rx, '$', rx_len);
    return fake_i2c_stream_result;
}
static uint8_t fake_backlight;
static esp_err_t fake_backlight_result;
static inline esp_err_t i2c_master_transmit(i2c_master_dev_handle_t d, const uint8_t *tx, size_t n, int t) {
    (void)d; (void)t;
    if (fake_is_receiver((int)(intptr_t)d)) return fake_receiver_write((int)(intptr_t)d, tx, n);
    if (fake_is_register_device(d)) {
        assert(n == 2);
        fake_registers[(intptr_t)d][tx[0]] = tx[1];
        return ESP_OK;
    }
    if (d == (void *)0x24 && n == 2)
        memcpy(fake_expander_writes[fake_expander_write_count++ % 32], tx, 2);
    if (d == (void *)0x42) {
        assert(n <= sizeof(fake_gps_write));
        memcpy(fake_gps_write, tx, n);
        fake_gps_write_size = n;
        return fake_gps_write_result;
    }
    if (d == (void *)0x6b) {
        assert(n == 2 && tx[0] < sizeof(fake_imu_registers));
        if (tx[0] == fake_imu_fail_write) return ESP_FAIL;
        memcpy(fake_imu_writes[fake_imu_write_count++ % 16], tx, 2);
        fake_imu_registers[tx[0]] = tx[1];
        return ESP_OK;
    }
    if (n == 2 && tx[0] == 0x05) {
        if (fake_backlight_result == ESP_OK) fake_backlight = tx[1];
        return fake_backlight_result;
    }
    return ESP_OK;
}
static uint8_t fake_touch_report[9];
static inline esp_err_t i2c_master_receive(i2c_master_dev_handle_t d, uint8_t *rx, size_t n, int t) {
    (void)d; (void)t;
    if (fake_is_receiver((int)(intptr_t)d)) return fake_receiver_read((int)(intptr_t)d, rx, n);
    assert(n == sizeof(fake_touch_report));
    memcpy(rx, fake_touch_report, n);
    return ESP_OK;
}

/* Minimal SPI, GPIO and panel surfaces used by the board driver. */
enum { GPIO_PULLUP_ONLY, GPIO_MODE_INPUT, GPIO_PULLUP_ENABLE, GPIO_MODE_OUTPUT, GPIO_MODE_INPUT_OUTPUT_OD,
       MALLOC_CAP_DMA = 1, MALLOC_CAP_INTERNAL = 2, MALLOC_CAP_SPIRAM = 4, MALLOC_CAP_8BIT = 8,
       SPI2_HOST = 2, SPI_DMA_CH_AUTO = 0, LCD_RGB_ELEMENT_ORDER_RGB = 0, LCD_RGB_ELEMENT_ORDER_BGR = 1, LCD_RGB_DATA_ENDIAN_BIG = 0 };
typedef struct { uint64_t pin_bit_mask; int mode, pull_up_en; } gpio_config_t;
static inline esp_err_t gpio_config(const gpio_config_t *c) { (void)c; return ESP_OK; }
/* A chip that still has bits to send holds the data line low and lets go after this
 * many clocks on the line named here. */
static int fake_gpio_levels[64], fake_i2c_clock_pin = -1, fake_i2c_data_pin = -1;
static unsigned fake_i2c_held_clocks, fake_i2c_stops;
static inline esp_err_t gpio_set_level(int pin, int val) {
    if (pin == fake_i2c_clock_pin && val && !fake_gpio_levels[pin] && fake_i2c_held_clocks) --fake_i2c_held_clocks;
    if (pin == fake_i2c_data_pin && val && !fake_gpio_levels[pin] && fake_gpio_levels[fake_i2c_clock_pin]) ++fake_i2c_stops;
    fake_gpio_levels[pin] = val;
    return ESP_OK;
}
static inline int gpio_get_level(int pin) {
    if (pin == fake_i2c_data_pin && fake_i2c_held_clocks) return 0;
    return fake_gpio_levels[pin];
}
static inline esp_err_t gpio_set_direction(int pin, int mode) { (void)pin; (void)mode; return ESP_OK; }
static inline esp_err_t gpio_reset_pin(int pin) { fake_gpio_levels[pin] = 1; return ESP_OK; }
static inline void esp_rom_delay_us(uint32_t us) { (void)us; }
static inline esp_err_t gpio_set_pull_mode(int pin, int val) { (void)pin; (void)val; return ESP_OK; }
static inline void *heap_caps_malloc(size_t n, int caps) { (void)caps; return malloc(n); }
typedef struct { int slot, max_freq_khz; } sdmmc_host_t;
typedef struct { int unused; } sdmmc_card_t;
typedef struct { int host_id, gpio_cs; } sdspi_device_config_t;
typedef struct { bool format_if_mount_failed; int max_files, allocation_unit_size; } esp_vfs_fat_sdmmc_mount_config_t;
#define SDSPI_HOST_DEFAULT() ((sdmmc_host_t){0})
#define SDSPI_DEVICE_CONFIG_DEFAULT() ((sdspi_device_config_t){0})
static unsigned fake_sd_mounts, fake_sd_failures;
static int fake_sd_khz;
static inline esp_err_t esp_vfs_fat_sdspi_mount(const char *p, const sdmmc_host_t *h,
                const sdspi_device_config_t *s, const esp_vfs_fat_sdmmc_mount_config_t *c, sdmmc_card_t **card) {
    (void)p; (void)s; (void)c; (void)card;
    ++fake_sd_mounts;
    fake_sd_khz = h->max_freq_khz;
    if (fake_sd_failures) { --fake_sd_failures; return ESP_ERR_TIMEOUT; }
    return ESP_OK;
}
typedef struct { int sclk_io_num, mosi_io_num, miso_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz; } spi_bus_config_t;
static inline esp_err_t spi_bus_initialize(int b, const spi_bus_config_t *c, int dma) { (void)b; (void)c; (void)dma; return ESP_OK; }
typedef void *esp_lcd_panel_handle_t;
typedef void *esp_lcd_panel_io_handle_t;
typedef intptr_t esp_lcd_spi_bus_handle_t;
typedef struct { int unused; } esp_lcd_panel_io_event_data_t;
typedef struct { int dc_gpio_num, cs_gpio_num, pclk_hz, lcd_cmd_bits, lcd_param_bits, spi_mode, trans_queue_depth;
    bool (*on_color_trans_done)(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *);
    void *user_ctx; } esp_lcd_panel_io_spi_config_t;
typedef struct { int reset_gpio_num, rgb_ele_order, data_endian, bits_per_pixel; } esp_lcd_panel_dev_config_t;
static esp_lcd_panel_io_spi_config_t fake_lcd_io;
static bool fake_defer_completion;
static inline esp_err_t esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t b,
                      const esp_lcd_panel_io_spi_config_t *c, esp_lcd_panel_io_handle_t *io) {
    (void)b; (void)io; fake_lcd_io = *c; return ESP_OK;
}
static inline esp_err_t esp_lcd_new_panel_st7789(esp_lcd_panel_io_handle_t io,
                       const esp_lcd_panel_dev_config_t *c, esp_lcd_panel_handle_t *p) {
    (void)io; (void)c; (void)p; return ESP_OK;
}
static inline esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t p) { (void)p; return ESP_OK; }
static inline esp_err_t esp_lcd_panel_invert_color(esp_lcd_panel_handle_t p, bool b) { (void)p; (void)b; return ESP_OK; }
static inline esp_err_t esp_lcd_panel_disp_on_off(esp_lcd_panel_handle_t p, bool b) { (void)p; (void)b; return ESP_OK; }
enum { LCD_CMD_SLPIN = 0x10, LCD_CMD_SLPOUT = 0x11, LCD_CMD_CASET = 0x2A, LCD_CMD_RASET = 0x2B,
       LCD_CMD_RAMWR = 0x2C, LCD_CMD_RAMWRC = 0x3C };
static esp_err_t fake_panel_command_result;
static int fake_panel_command;
static uint8_t fake_backlight_at_command;
static unsigned fake_panel_command_count, fake_bitmap_count;
static uint16_t fake_panel_ram[FAKE_PANEL_HEIGHT][FAKE_PANEL_WIDTH];
static size_t fake_bitmap_pixels;
static esp_err_t fake_bitmap_result;
/* The address window as CASET and RASET carry it, both ends included, and how far a
 * write has gone into it. Any command but a continued write ends the write. */
static int fake_window_left, fake_window_right, fake_window_top, fake_window_bottom;
static size_t fake_window_written;
static bool fake_write_open;
static inline esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *data, size_t n) {
    (void)io;
    fake_panel_command = cmd;
    fake_backlight_at_command = fake_backlight;
    ++fake_panel_command_count;
    if (fake_panel_command_result != ESP_OK) return fake_panel_command_result;
    fake_write_open = false;
    if (cmd == LCD_CMD_CASET || cmd == LCD_CMD_RASET) {
        const uint8_t *ends = data;
        assert(n == 4);
        const int first = ends[0] << 8 | ends[1], last = ends[2] << 8 | ends[3];
        if (cmd == LCD_CMD_CASET) fake_window_left = first, fake_window_right = last;
        else fake_window_top = first, fake_window_bottom = last;
    }
    return ESP_OK;
}
/* The controller's address order as ST7789 defines it: MV exchanges the axes a window
 * is given in, and MX and MY reverse the physical column and row. */
static bool fake_swap_xy, fake_mirror_x, fake_mirror_y;
static inline esp_err_t esp_lcd_panel_swap_xy(esp_lcd_panel_handle_t p, bool swap) {
    (void)p;
    if (fake_panel_command_result != ESP_OK) return fake_panel_command_result;
    fake_write_open = false;
    fake_swap_xy = swap;
    return ESP_OK;
}
static inline esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t p, bool x, bool y) {
    (void)p;
    if (fake_panel_command_result != ESP_OK) return fake_panel_command_result;
    fake_write_open = false;
    fake_mirror_x = x;
    fake_mirror_y = y;
    return ESP_OK;
}
/* Pixels into the window, left to right and then down, from its corner for RAMWR and
 * from where the last write stopped for RAMWRC. */
static inline esp_err_t esp_lcd_panel_io_tx_color(esp_lcd_panel_io_handle_t io, int cmd,
                                                  const void *pixels, size_t bytes) {
    (void)io;
    const int across = fake_swap_xy ? FAKE_PANEL_HEIGHT : FAKE_PANEL_WIDTH,
              down = fake_swap_xy ? FAKE_PANEL_WIDTH : FAKE_PANEL_HEIGHT;
    assert(0 <= fake_window_left && fake_window_left <= fake_window_right && fake_window_right < across);
    assert(0 <= fake_window_top && fake_window_top <= fake_window_bottom && fake_window_bottom < down);
    assert(cmd == LCD_CMD_RAMWR || (cmd == LCD_CMD_RAMWRC && fake_write_open));
    if (fake_bitmap_result != ESP_OK) return fake_bitmap_result;
    if (cmd == LCD_CMD_RAMWR) fake_window_written = 0;
    fake_write_open = true;
    const size_t width = (size_t)(fake_window_right - fake_window_left + 1);
    const size_t count = bytes / sizeof(uint16_t);
    assert(bytes % sizeof(uint16_t) == 0 && count > 0);
    assert(fake_window_written + count <= width * (size_t)(fake_window_bottom - fake_window_top + 1));
    for (size_t i = 0; i < count; ++i, ++fake_window_written) {
        const int x = fake_window_left + (int)(fake_window_written % width);
        const int y = fake_window_top + (int)(fake_window_written / width);
        const int column = fake_swap_xy ? y : x, line = fake_swap_xy ? x : y;
        fake_panel_ram[fake_mirror_y ? FAKE_PANEL_HEIGHT - 1 - line : line]
                      [fake_mirror_x ? FAKE_PANEL_WIDTH - 1 - column : column] =
            ((const uint16_t *)pixels)[i];
    }
    ++fake_bitmap_count;
    fake_bitmap_pixels += count;
    assert(!fake_sending);
    fake_sending = pixels;
    fake_sending_bytes = bytes;
    fake_sending_sum = fake_buffer_sum();
    if (!fake_defer_completion)
        fake_lcd_io.on_color_trans_done(NULL, NULL, fake_lcd_io.user_ctx);
    return ESP_OK;
}
/* The panel driver's own call: a window and one write that fills it. */
static inline esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int left, int top,
                                                  int right, int bottom, const void *pixels) {
    (void)p;
    const int across = fake_swap_xy ? FAKE_PANEL_HEIGHT : FAKE_PANEL_WIDTH,
              down = fake_swap_xy ? FAKE_PANEL_WIDTH : FAKE_PANEL_HEIGHT;
    assert(0 <= left && left < right && right <= across && 0 <= top && top < bottom && bottom <= down);
    if (fake_bitmap_result != ESP_OK) return fake_bitmap_result;
    fake_window_left = left, fake_window_right = right - 1;
    fake_window_top = top, fake_window_bottom = bottom - 1;
    const esp_err_t result = esp_lcd_panel_io_tx_color(NULL, LCD_CMD_RAMWR, pixels,
                                                       (size_t)(right - left) * (bottom - top) * sizeof(uint16_t));
    fake_write_open = false;
    return result;
}
