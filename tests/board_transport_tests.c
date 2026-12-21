#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "board_fake.h"
#include "../components/warhog_board/warhog_board.c"
#include "../components/warhog_board/qmi8658.c"

static void reset_fake(void) {
    free(dma_strip); dma_strip = NULL;
    free(last_presented); last_presented = NULL;
    valid_strip_mask = 0;
    awaiting_lcd_completion = false;
    fake_sending = NULL;
    fake_transfer_done = fake_defer_completion = false;
    panel_may_be_asleep = false;
    fake_panel_command_count = fake_bitmap_count = 0;
    fake_bitmap_pixels = 0;
    fake_bitmap_result = ESP_OK;
    fake_panel_command_result = fake_backlight_result = ESP_OK;
    fake_swap_xy = fake_mirror_x = fake_mirror_y = false;
    fake_write_open = false;
    fake_waiter_outranks = false;
    fake_isr_yields = 0;
    init_attempted = false;
    fake_delayed_ticks = fake_i2c_init_count = fake_i2c_reset_count = 0;
    memset(fake_i2c_probe_failures, 0, sizeof(fake_i2c_probe_failures));
    fake_i2c_initial_probe_error = ESP_ERR_NOT_FOUND;
    fake_i2c_reset_result = ESP_OK;
    fake_mutex_busy = false;
    memset(fake_touch_report, 0, sizeof(fake_touch_report));
    fake_lock_calls = fake_unlock_calls = 0;
    fake_event_count = fake_queue_resets = fake_uart_install_count = fake_uart_queue_capacity = 0;
    fake_uart_read_count = fake_uart_flush_count = fake_uart_timeout = 0;
    fake_uart_result = 4; fake_uart_during_read_event = fake_uart_during_flush_event = -1;
    fake_uart_flush_result = ESP_OK;
    fake_gps_write_size = 0; fake_gps_write_result = ESP_OK;
    fake_i2c_probe_count = fake_i2c_add_count = fake_i2c_count_reads = fake_i2c_stream_reads = 0;
    fake_i2c_stream_size = 0; fake_i2c_available = 0;
    fake_i2c_probe_result = fake_i2c_count_result = fake_i2c_stream_result = ESP_OK;
    uart_ready = false; gps_uart_events = NULL; gps_ddc_dev = NULL;
    init_status = ESP_OK; i2c_mutex = (void *)1; i2c_bus = (void *)3;
}

static void onboard_probe_contracts(void) {
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    assert(fake_i2c_probe_count == 2 && fake_i2c_reset_count == 0);
    const unsigned panel_reset_ticks = fake_delayed_ticks;

    reset_fake();
    fake_i2c_probe_failures[CH32_ADDR] = 1;
    assert(warhog_board_init() == ESP_OK);
    assert(fake_i2c_probe_count == 3 && fake_i2c_reset_count == 0);
    assert(fake_delayed_ticks == panel_reset_ticks + BOOT_PROBE_DELAY_MS);

    reset_fake();
    fake_i2c_probe_failures[CH32_ADDR] = BOOT_PROBE_ATTEMPTS - 1;
    fake_i2c_probe_failures[TOUCH_ADDR] = BOOT_PROBE_ATTEMPTS - 1;
    assert(warhog_board_init() == ESP_OK);
    assert(fake_i2c_probe_count == 2 * BOOT_PROBE_ATTEMPTS);
    assert(fake_i2c_init_count == 1 && fake_i2c_add_count == 2 && fake_i2c_reset_count == 1);

    reset_fake();
    fake_i2c_probe_result = ESP_ERR_NOT_FOUND;
    assert(warhog_board_init() == ESP_ERR_NOT_FOUND);
    assert(warhog_board_init() == ESP_ERR_NOT_FOUND);
    assert(fake_i2c_init_count == 1 && fake_i2c_add_count == 1 && fake_i2c_reset_count == 1);
    assert(fake_i2c_probe_count == BOOT_PROBE_ATTEMPTS);
    assert(fake_delayed_ticks == (BOOT_PROBE_ATTEMPTS - 1) * BOOT_PROBE_DELAY_MS);

    reset_fake();
    fake_i2c_probe_failures[TOUCH_ADDR] = 1;
    fake_i2c_initial_probe_error = ESP_ERR_TIMEOUT;
    assert(warhog_board_init() == ESP_OK);
    assert(fake_i2c_probe_count == 3 && fake_i2c_reset_count == 1);

    reset_fake();
    fake_i2c_probe_result = ESP_ERR_TIMEOUT;
    fake_i2c_reset_result = ESP_FAIL;
    assert(warhog_board_init() == ESP_FAIL);
    assert(fake_i2c_probe_count == 1 && fake_i2c_reset_count == 1);

    reset_fake();
    fake_i2c_probe_result = ESP_ERR_INVALID_STATE;
    assert(warhog_board_init() == ESP_ERR_INVALID_STATE);
    assert(fake_i2c_probe_count == 1 && fake_i2c_reset_count == 0 && fake_delayed_ticks == 0);
}

static void touch_report_contracts(void) {
    reset_fake();
    warhog_touch_t touch;
    fake_touch_report[3] = 1;
    fake_touch_report[8] = 0x10;
    fake_touch_report[4] = 239;
    fake_touch_report[5] = 0x3f;
    fake_touch_report[7] = 0x10; /* native (239, 319) */
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 1);
    assert(touch.x == 319 && touch.y == 0);

    fake_touch_report[4] = 240;
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);
    fake_touch_report[4] = 239;
    fake_touch_report[5] = 0x40; /* native y = 320 */
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);
    fake_touch_report[5] = 0x3f;
    fake_touch_report[3] = 6;
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);

    fake_touch_report[3] = 0;
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 0);
    fake_touch_report[3] = 1;
    fake_touch_report[8] = 0;
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 0);
    fake_touch_report[3] = 2; /* The first finger lifted; another contact is present. */
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 2);
    fake_touch_report[3] = 1;
    fake_touch_report[8] = 0x21; /* Hold, finger ID 1. */
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 1);
    fake_touch_report[8] = 0x31;
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);
}

static void display_power_contracts(void) {
    static uint16_t frame[WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT];
    reset_fake();
    assert(warhog_board_init() == ESP_OK && fake_backlight == 0);
    assert(warhog_board_present(frame) == ESP_OK);
    assert(fake_bitmap_count == NATIVE_HEIGHT / STRIP_ROWS);
    assert(warhog_board_set_brightness(75) == ESP_OK);
    assert(fake_panel_command_count == 0 && fake_backlight == 191);

    const unsigned initial_ticks = fake_delayed_ticks;
    assert(warhog_board_set_brightness(0) == ESP_OK);
    assert(fake_panel_command == LCD_CMD_SLPIN && fake_backlight_at_command == 0);
    assert(fake_delayed_ticks >= initial_ticks + 5);
    warhog_touch_t touch;
    assert(warhog_board_touch_read(&touch) == ESP_OK);
    frame[0] = 1;
    assert(warhog_board_present(frame) == ESP_OK);
    assert(fake_bitmap_count == NATIVE_HEIGHT / STRIP_ROWS + 1);
    assert(fake_panel_command_count == 1 && fake_backlight == 0);
    const unsigned sleep_ticks = fake_delayed_ticks;
    assert(warhog_board_set_brightness(75) == ESP_OK);
    assert(fake_panel_command == LCD_CMD_SLPOUT && fake_backlight_at_command == 0);
    assert(fake_backlight == 191 && fake_delayed_ticks >= sleep_ticks + 120);

    /* The panel may have accepted SLPIN even when the host reported failure.
     * Reversing that request must wake it; a failed wake must keep it dark. */
    fake_panel_command_result = ESP_FAIL;
    assert(warhog_board_set_brightness(0) == ESP_FAIL && fake_backlight == 0);
    assert(warhog_board_set_brightness(75) == ESP_FAIL);
    assert(fake_panel_command == LCD_CMD_SLPOUT && fake_backlight == 0);
    fake_panel_command_result = ESP_OK;
    assert(warhog_board_set_brightness(75) == ESP_OK && fake_backlight == 191);

    fake_backlight_result = ESP_FAIL;
    const unsigned previous_commands = fake_panel_command_count;
    assert(warhog_board_set_brightness(0) == ESP_FAIL);
    assert(fake_panel_command_count == previous_commands);
    fake_backlight_result = ESP_OK;
    assert(warhog_board_set_brightness(0) == ESP_OK);
    fake_backlight_result = ESP_FAIL;
    assert(warhog_board_set_brightness(75) == ESP_FAIL && fake_backlight == 0);
    fake_backlight_result = ESP_OK;
    assert(warhog_board_set_brightness(75) == ESP_OK && fake_backlight == 191);
    assert(fake_lock_calls == fake_unlock_calls + fake_bitmap_count); /* DMA done takes */
}

static void check_panel_pixels(const uint16_t *frame) {
    for (unsigned y = 0; y < WARHOG_SCREEN_HEIGHT; ++y) {
        for (unsigned x = 0; x < WARHOG_SCREEN_WIDTH; ++x) {
            const uint16_t rgb = frame[y * WARHOG_SCREEN_WIDTH + x];
            assert(fake_panel_ram[x][WARHOG_SCREEN_HEIGHT - 1 - y] == (uint16_t)((rgb << 8) | (rgb >> 8)));
        }
    }
}

static void display_update_contracts(void) {
    static uint16_t frame[WARHOG_SCREEN_HEIGHT * WARHOG_SCREEN_WIDTH];
    const size_t full_frame = WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT;
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    for (unsigned y = 0; y < WARHOG_SCREEN_HEIGHT; ++y)
        for (unsigned x = 0; x < WARHOG_SCREEN_WIDTH; ++x)
            frame[y * WARHOG_SCREEN_WIDTH + x] = (uint16_t)(319 * y + 17 * x);
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);
    check_panel_pixels(frame);
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);

    frame[0] ^= 1;
    frame[100 * WARHOG_SCREEN_WIDTH + STRIP_ROWS - 1] ^= 2;
    frame[77 * WARHOG_SCREEN_WIDTH + STRIP_ROWS] ^= 4;
    frame[full_frame - 1] ^= 8;
    assert(warhog_board_present(frame) == ESP_OK);
    /* Clean landscape bands separate the isolated changes in the first strip. */
    assert(fake_bitmap_pixels == full_frame + 4 * STRIP_ROWS);
    check_panel_pixels(frame);

    /* A change crossing a landscape band boundary stays in one transfer. */
    const unsigned before = fake_bitmap_count;
    fake_bitmap_pixels = 0;
    frame[15 * WARHOG_SCREEN_WIDTH] ^= 1;
    frame[16 * WARHOG_SCREEN_WIDTH] ^= 1;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_count == before + 1);
    assert(fake_bitmap_pixels == 2 * STRIP_ROWS);
    check_panel_pixels(frame);

    fake_bitmap_pixels = 0;
    frame[0] ^= 1;
    fake_bitmap_result = ESP_FAIL;
    assert(warhog_board_present(frame) == ESP_FAIL);
    /* An uncertain write must be refreshed even if the next frame reverts it. */
    fake_panel_ram[0][NATIVE_WIDTH - 1] ^= 0xff;
    frame[0] ^= 1;
    fake_bitmap_result = ESP_OK;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == NATIVE_WIDTH * STRIP_ROWS);
    check_panel_pixels(frame);

    free(last_presented);
    last_presented = NULL;
    fake_bitmap_pixels = 0;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);
    check_panel_pixels(frame);

    /* The end of a transfer asks for the switch to the task that waits for it, once for
     * each transfer, when that task outranks the one that was running. The panel layer
     * drops the callback's own answer, and the waiting task would run at the next tick. */
    assert(fake_isr_yields == 0);
    fake_bitmap_count = 0;
    fake_waiter_outranks = true;
    assert(warhog_board_present(frame) == ESP_OK);
    assert(fake_bitmap_count == NATIVE_HEIGHT / STRIP_ROWS && fake_isr_yields == fake_bitmap_count);
    fake_waiter_outranks = false;
    assert(warhog_board_present(frame) == ESP_OK && fake_isr_yields == NATIVE_HEIGHT / STRIP_ROWS);
}

static void delayed_display_completion(void) {
    static uint16_t frame[WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT];
    reset_fake();
    assert(warhog_board_init() == ESP_OK && warhog_board_present(frame) == ESP_OK);
    const unsigned first_frame = fake_bitmap_count;

    frame[STRIP_ROWS] = 0x1234;
    fake_defer_completion = true;
    assert(warhog_board_present(frame) == ESP_ERR_TIMEOUT);
    assert(fake_bitmap_count == first_frame + 1 && dma_strip[0] == 0x3412);

    /* The caller reuses the frame while the LCD still owns the first update. */
    frame[STRIP_ROWS] = 0;
    frame[0] = 0x5678;
    assert(warhog_board_present(frame) == ESP_ERR_TIMEOUT);
    assert(dma_strip[0] == 0x3412 && fake_bitmap_count == first_frame + 1);
    assert(warhog_board_set_brightness(0) == ESP_ERR_TIMEOUT && fake_panel_command_count == 0);

    fake_lcd_io.on_color_trans_done(NULL, NULL, fake_lcd_io.user_ctx);
    fake_defer_completion = false;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_count == first_frame + 3);
    check_panel_pixels(frame);
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_count == first_frame + 3);
    assert(warhog_board_set_brightness(0) == ESP_OK);
}

static void uart_contracts(void) {
    uint8_t data[256];
    const uint8_t command[] = {0xb5, 0x62, 0x06};
    reset_fake();
    assert(warhog_board_gps_uart_write(command, sizeof(command)) == ESP_ERR_INVALID_STATE);
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_uart_init(1199) == ESP_ERR_INVALID_ARG);
    assert(fake_uart_install_count == 0);
    assert(warhog_board_gps_uart_init(9600) == ESP_OK);
    assert(fake_uart_install_count == 1 && fake_uart_queue_capacity == GPS_UART_EVENT_COUNT);
    assert(warhog_board_gps_uart_write(NULL, sizeof(command)) == ESP_ERR_INVALID_ARG);
    fake_uart_written = 1;
    assert(warhog_board_gps_uart_write(command, sizeof(command)) == ESP_FAIL);
    fake_uart_written = sizeof(command);
    assert(warhog_board_gps_uart_write(command, sizeof(command)) == ESP_OK);
    assert(fake_gps_write_size == sizeof(command) && !memcmp(command, fake_gps_write, sizeof(command)));
    assert(warhog_board_gps_uart_read(NULL, sizeof(data), 30) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_uart_read(data, 0, 30) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_uart_read(data, (size_t)INT_MAX + 1, 30) == WARHOG_GPS_READ_ERROR);
    fake_push_event(UART_DATA);
    assert(warhog_board_gps_uart_read(data, sizeof(data), 3000) == 4);
    assert(fake_event_count == 0 && fake_uart_timeout == 1000 && data[0] == '$');

    const int errors[] = {UART_FIFO_OVF, UART_BUFFER_FULL, UART_FRAME_ERR, UART_PARITY_ERR, UART_BREAK};
    for (unsigned i = 0; i < sizeof(errors) / sizeof(*errors); ++i) {
        const unsigned reads = fake_uart_read_count, flushes = fake_uart_flush_count;
        fake_push_event(UART_DATA); fake_push_event(errors[i]);
        assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_STREAM_LOST);
        assert(fake_uart_read_count == reads && fake_uart_flush_count == flushes + 1);
        assert(fake_event_count == 0 && uart_ready);
        assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == 4);
        fake_uart_during_read_event = errors[i];
        assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_STREAM_LOST);
    }
    for (int i = 0; i < GPS_UART_EVENT_COUNT; ++i) fake_push_event(UART_DATA);
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_STREAM_LOST);
    assert(fake_event_count == 0);
    fake_push_event(UART_FIFO_OVF); fake_uart_during_flush_event = UART_FRAME_ERR;
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_STREAM_LOST);
    assert(fake_event_count == 1); /* new error after RX resumes must survive */
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_STREAM_LOST);
    assert(fake_event_count == 0);
    fake_uart_flush_result = ESP_FAIL;
    fake_push_event(UART_FIFO_OVF);
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_READ_ERROR);
    fake_uart_flush_result = ESP_OK;
    fake_uart_result = -1;
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_READ_ERROR);
    fake_push_event(UART_FRAME_ERR);
    assert(warhog_board_gps_uart_init(115200) == ESP_OK);
    assert(fake_uart_install_count == 1 && fake_event_count == 0);
}

static void ddc_contracts(void) {
    uint8_t data[256];
    const uint8_t command[] = {0xb5, 0x62, 0x06};
    reset_fake();
    assert(warhog_board_gps_ddc_write(command, sizeof(command)) == ESP_ERR_INVALID_STATE);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_ddc_init(0x58) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_gps_ddc_init(0x42) == ESP_OK);
    assert(fake_i2c_probe_count == 1 && fake_i2c_add_count == 1);
    fake_i2c_probe_result = ESP_ERR_TIMEOUT;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_ERR_TIMEOUT);
    assert(fake_i2c_probe_count == 2 && fake_i2c_add_count == 1 && fake_i2c_reset_count == 0);
    fake_i2c_probe_result = ESP_OK;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_OK);
    assert(fake_i2c_probe_count == 3 && fake_i2c_add_count == 1);
    assert(fake_lock_calls == fake_unlock_calls);
    assert(warhog_board_gps_ddc_write(command, 1) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_gps_ddc_write(data, sizeof(data)) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_gps_ddc_write(NULL, sizeof(command)) == ESP_ERR_INVALID_ARG);
    fake_gps_write_result = ESP_FAIL;
    assert(warhog_board_gps_ddc_write(command, sizeof(command)) == ESP_FAIL);
    fake_gps_write_result = ESP_OK;
    assert(warhog_board_gps_ddc_write(command, sizeof(command)) == ESP_OK);
    assert(fake_gps_write_size == sizeof(command) && !memcmp(command, fake_gps_write, sizeof(command)));
    fake_mutex_busy = true;
    assert(warhog_board_gps_ddc_write(command, sizeof(command)) == ESP_ERR_TIMEOUT);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    assert(fake_i2c_count_reads == 0);
    fake_mutex_busy = false;
    assert(warhog_board_gps_ddc_read(NULL, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_ddc_read(data, 0) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    assert(fake_i2c_stream_reads == 0);
    fake_i2c_available = 512;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_DDC_CHUNK);
    assert(fake_i2c_stream_size == WARHOG_GPS_DDC_CHUNK);
    assert(warhog_board_gps_ddc_read(data, 8) == 8 && fake_i2c_stream_size == 8);
    fake_i2c_available = UINT16_MAX;
    unsigned streams = fake_i2c_stream_reads;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    assert(fake_i2c_stream_reads == streams);
    fake_i2c_available = 32; fake_i2c_count_result = ESP_FAIL;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    assert(fake_i2c_stream_reads == streams);
    fake_i2c_count_result = ESP_OK; fake_i2c_stream_result = ESP_FAIL;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    assert(fake_lock_calls == fake_unlock_calls + 2); /* busy read and write */
}

static void battery_contracts(void) {
    reset_fake();
    ch32_dev = (void *)8;
    uint16_t mv = 123;
    uint8_t percent = 12;
    assert(warhog_board_read_battery(NULL, &percent) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_read_battery(&mv, NULL) == ESP_ERR_INVALID_ARG);
    init_status = ESP_FAIL;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_ERR_INVALID_STATE);
    init_status = ESP_OK;
    fake_mutex_busy = true;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_ERR_TIMEOUT);
    assert(fake_battery_reads == 0 && mv == 123 && percent == 12);

    fake_mutex_busy = false;
    for (unsigned i = 0; i < 8; ++i) fake_battery_adc[i] = (i % 2) ? 398 : 392;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_OK);
    assert(fake_battery_device == ch32_dev && fake_battery_reads == 8);
    assert(mv == 3823 && percent == 50); /* mean raw 395, validated little-endian */

    for (unsigned i = 0; i < 8; ++i) fake_battery_adc[i] = 328;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_OK && percent == 0);
    for (unsigned i = 0; i < 8; ++i) fake_battery_adc[i] = 438;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_OK && percent == 100);

    /* A single bad sample must not average into a believable percentage. */
    const uint16_t invalid[] = {0, 200, 460, UINT16_MAX};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        fake_battery_reads = 0;
        fake_battery_adc[4] = invalid[i];
        mv = 123; percent = 12;
        assert(warhog_board_read_battery(&mv, &percent) == ESP_ERR_INVALID_RESPONSE);
        assert(fake_battery_reads == 5 && mv == 123 && percent == 12);
    }
    fake_battery_result = ESP_FAIL;
    assert(warhog_board_read_battery(&mv, &percent) == ESP_FAIL);
    assert(mv == 123 && percent == 12 && fake_lock_calls == fake_unlock_calls + 1);
}

/* Split fractional ADC counts over the same eight conversions as the board. */
static warhog_battery_status_t gauge_sample(unsigned now_ms, unsigned mv) {
    unsigned counts = (mv * 1023U * 8 + 4950) / 9900;
    for (unsigned i = 0; i < 8; ++i)
        fake_battery_adc[i] = counts / 8 + (i < counts % 8);
    warhog_battery_status_t status;
    const bool fresh = warhog_board_sample_battery(now_ms, &status);
    assert(fresh == (fake_battery_result == ESP_OK && mv >= 2500 && mv <= 4350));
    assert((status.trend != WARHOG_BATTERY_TREND_NO_SAMPLE) == fresh);
    return status;
}

static void battery_gauge_contracts(void) {
    reset_fake();
    fake_battery_result = ESP_OK;
    unsigned now = 0;
    warhog_battery_status_t s = gauge_sample(now, 3821);
    assert(s.percent == 50 && s.minutes_remaining == -1 && s.trend == WARHOG_BATTERY_TREND_UNKNOWN);
    now += 10000;
    s = gauge_sample(now, 3570); /* Isolated, electrically plausible radio sag. */
    assert(s.percent == 50 && s.millivolts >= 3820);
    for (unsigned i = 0; i < 65; ++i) {
        now += 10000;
        s = gauge_sample(now, (i % 2) ? 3811 : 3820);
        assert(s.percent == 50 && s.minutes_remaining == -1);
    }
    assert(s.trend == WARHOG_BATTERY_TREND_STEADY);

    now += 60000;
    for (unsigned i = 0; i <= 60; ++i) {
        s = gauge_sample(now, 4075 - i);
        if (i < 60) assert(s.minutes_remaining == -1);
        now += 10000;
    }
    assert(s.trend == WARHOG_BATTERY_TREND_FALLING);
    assert(s.minutes_remaining >= 85 && s.minutes_remaining <= 125 && s.minutes_remaining % 5 == 0);

    fake_battery_result = ESP_ERR_TIMEOUT;
    warhog_battery_status_t lost = gauge_sample(now, 4015);
    assert(lost.millivolts == s.millivolts && lost.percent == s.percent);
    assert(lost.minutes_remaining == -1);
    lost = gauge_sample(now + 20000, 4015);
    assert(lost.millivolts == 0 && lost.percent == -1 && lost.minutes_remaining == -1);

    fake_battery_result = ESP_OK;
    now += 30000;
    for (unsigned i = 0; i <= 65; ++i) {
        s = gauge_sample(now, 4000 + i);
        now += 10000;
    }
    assert(s.trend == WARHOG_BATTERY_TREND_RISING && s.minutes_remaining == -1);
    warhog_board_reset_battery_trend();
    s = gauge_sample(now, 4065);
    assert(s.percent > 0 && s.trend == WARHOG_BATTERY_TREND_UNKNOWN && s.minutes_remaining == -1);

    /* An abrupt sustained load change restarts the window. */
    now += 60000;
    for (unsigned i = 0; i <= 60; ++i) {
        s = gauge_sample(now, 4060 - i);
        now += 10000;
    }
    assert(s.minutes_remaining > 0);
    gauge_sample(now, 4080);
    now += 10000;
    s = gauge_sample(now, 4080);
    assert(s.trend == WARHOG_BATTERY_TREND_UNKNOWN && s.minutes_remaining == -1);
    now += 10000;
    s = gauge_sample(now, 2400); /* Physically implausible reading is suppressed immediately. */
    assert(s.millivolts == 0 && s.percent == -1);

    /* An orderly discharge followed by a slow recovery invalidates even
     * though none of the individual samples trips the load-step threshold. */
    now += 10000;
    for (unsigned i = 0; i <= 60; ++i) {
        s = gauge_sample(now, 4050 - i);
        now += 10000;
    }
    assert(s.minutes_remaining > 0);
    /* One radio burst under load must not spoil an established forecast. */
    int previous_minutes = s.minutes_remaining;
    uint16_t previous_mv = s.millivolts;
    s = gauge_sample(now, 3720);
    now += 10000;
    assert(s.trend == WARHOG_BATTERY_TREND_FALLING && s.minutes_remaining > 0);
    assert(s.millivolts + 2 >= previous_mv && abs(s.minutes_remaining - previous_minutes) <= 5);
    s = gauge_sample(now, 3989);
    now += 10000;
    assert(s.trend == WARHOG_BATTERY_TREND_FALLING && s.minutes_remaining > 0);
    for (unsigned i = 1; i <= 12; ++i) {
        s = gauge_sample(now, 3990 + 2 * i);
        now += 10000;
    }
    assert(s.minutes_remaining == -1 && s.trend == WARHOG_BATTERY_TREND_UNKNOWN);

    /* A falling voltage alone cannot qualify an inconsistent depletion rate. */
    now += 60000;
    for (unsigned i = 0; i <= 60; ++i) {
        unsigned drop = i < 30 ? i / 3 : 10 + (i - 30) * 2;
        s = gauge_sample(now, 4060 - drop);
        now += 10000;
    }
    assert(s.trend == WARHOG_BATTERY_TREND_FALLING && s.minutes_remaining == -1);

    /* A static before/after offset must never be extrapolated into runtime. */
    now += 60000;
    for (unsigned i = 0; i <= 180; ++i) {
        s = gauge_sample(now, i < 64 ? 4080 : 4000);
        assert(s.minutes_remaining == -1);
        now += 10000;
    }
    assert(s.trend == WARHOG_BATTERY_TREND_STEADY);
    now += 60000;
    for (unsigned i = 0; i <= 60; ++i) {
        s = gauge_sample(now, 4050 - i);
        now += 10000;
    }
    assert(s.minutes_remaining > 0);
    for (unsigned i = 0; i < 24; ++i) {
        s = gauge_sample(now, 3990);
        now += 10000;
    }
    assert(s.minutes_remaining == -1);

    now += 60000;
    for (unsigned i = 0; i <= 65; ++i) {
        s = gauge_sample(now, 3680 - i);
        now += 10000;
    }
    assert(s.trend == WARHOG_BATTERY_TREND_FALLING && s.minutes_remaining == -1);
}

static void battery_filter_settles(void) {
    reset_fake();
    fake_battery_result = ESP_OK;
    const unsigned start_mv[] = {3760, 3880};
    for (unsigned i = 0; i < 2; ++i) {
        warhog_board_reset_battery();
        gauge_sample(0, start_mv[i]);
        warhog_battery_status_t s;
        for (unsigned ms = 10000; ms <= 300000; ms += 10000)
            s = gauge_sample(ms, 3821);
        uint16_t measured;
        assert(warhog_board_read_battery_mv(&measured) == ESP_OK);
        assert(s.millivolts == measured);
    }
}

static void imu_i16(unsigned reg, int value) {
    fake_imu_registers[reg] = (uint8_t)value;
    fake_imu_registers[reg + 1] = (uint8_t)((uint16_t)value >> 8);
}

static warhog_pose_t imu_tick(uint64_t ms) {
    warhog_pose_t pose;
    /* Timestamp rolls past 0xff during the sequence. */
    uint32_t count = 249 + (uint32_t)(ms / 16);
    fake_imu_registers[0x30] = (uint8_t)count;
    fake_imu_registers[0x31] = (uint8_t)(count >> 8);
    assert(warhog_board_sample_pose(ms, &pose) == ESP_OK);
    return pose;
}

static void pose_contracts(void) {
    reset_fake();
    warhog_pose_t pose;
    assert(warhog_board_sample_pose(0, NULL) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_sample_pose(0, &pose) == ESP_ERR_INVALID_RESPONSE);
    assert(!pose.valid && fake_imu_write_count == 0);
    const unsigned before_retry = fake_imu_read_count;
    assert(warhog_board_sample_pose(999, &pose) == ESP_ERR_INVALID_RESPONSE);
    assert(fake_imu_read_count == before_retry);

    fake_imu_registers[0] = 5;
    const uint8_t setup[][2] = {{8,0}, {2,0x40}, {3,0x17}, {4,0x77}, {8,3}};
    assert(!imu_tick(1000).valid);
    assert(fake_imu_write_count == 5 && !memcmp(fake_imu_writes, setup, sizeof(setup)));
    fake_imu_registers[0x2e] = 3;
    imu_i16(0x39, -8192); /* Back-mounted sensor, screen horizontal. */
    imu_i16(0x3f, 16);    /* Constant +1 degree/s zero offset, at 16 counts to the degree/s. */
    const unsigned ready = 2040, turned = ready + 1000;
    for (unsigned ms = 1040; ms < ready; ms += 40) assert(!imu_tick(ms).valid);
    pose = imu_tick(ready);
    assert(pose.valid && pose.yaw_deg == 0 && pose.incline_deg < 0.01f);
    imu_i16(0x3f, 91*16);
    for (unsigned ms = ready + 40; ms <= turned; ms += 40) pose = imu_tick(ms);
    assert(fabsf(pose.yaw_deg - 90) < 0.02f && pose.sample_ms == turned);
    fake_imu_registers[0x2e] = 1; /* Accel-only availability. */
    assert(imu_tick(turned + 40).sample_ms == turned);
    fake_imu_registers[0x2e] = 3;
    fake_imu_torn_read = true;
    assert(imu_tick(turned + 80).sample_ms == turned);
    fake_imu_torn_read = false;
    /* A busy bus is a stretch of missing data. The reference is held through it and the
     * turn across it is taken from the rates at its two ends. */
    const uint32_t first_reference = pose.reference;
    assert(first_reference != 0);
    fake_mutex_busy = true;
    assert(imu_tick(turned + 240).valid);
    pose = imu_tick(turned + 280);
    assert(pose.valid && pose.sample_ms == turned && fabsf(pose.yaw_deg - 90) < 0.02f);
    fake_mutex_busy = false;
    imu_i16(0x3f, 31*16); /* The turn slowed to 30 degrees/s somewhere in the gap. */
    pose = imu_tick(turned + 320);
    assert(pose.valid && pose.reference == first_reference && pose.sample_ms == turned + 320);
    assert(fabsf(pose.yaw_deg - (90 + (90 + 30) / 2 * 0.32f)) < 0.05f);
    /* Past 750 ms the turn is unknown and the reference ends. The offset is already
     * measured, so the next reading starts a new reference while the unit still turns. */
    fake_mutex_busy = true;
    assert(imu_tick(turned + 320 + 750).valid && !imu_tick(turned + 320 + 760).valid);
    fake_mutex_busy = false;
    pose = imu_tick(turned + 320 + 800);
    assert(pose.valid && pose.reference == first_reference + 1 && pose.yaw_deg == 0);
    pose = imu_tick(turned + 320 + 840);
    assert(pose.reference == first_reference + 1 && fabsf(pose.yaw_deg - 30 * 0.04f) < 0.01f);
    assert(warhog_board_stop_pose() == ESP_OK && fake_imu_registers[8] == 0);

    /* Upright, the horizontal sensor axis is now vertical in the world. After a stop
     * the first reading past the settling time is a reference, with no still interval. */
    imu_i16(0x39, 0); imu_i16(0x35, 8192); imu_i16(0x3f, 0);
    const unsigned upright = 5040, rotated = upright + 1000;
    assert(!imu_tick(4000).valid && !imu_tick(4200).valid);
    pose = imu_tick(4240);
    assert(pose.valid && pose.reference == first_reference + 2 && pose.yaw_deg == 0);
    for (unsigned ms = 4280; ms <= upright; ms += 40) pose = imu_tick(ms);
    assert(pose.valid && pose.yaw_deg == 0 && fabsf(pose.incline_deg - 90) < 0.01f);
    imu_i16(0x3b, 100*16);
    for (unsigned ms = upright + 40; ms <= rotated; ms += 40) pose = imu_tick(ms);
    assert(fabsf(pose.yaw_deg - 260) < 0.02f);
    /* A flick of the wrist at 900 degrees/s is inside the range and is counted. Only a
     * clipped rate, a turn of unknown size, ends the reference. */
    const uint32_t steady = pose.reference;
    imu_i16(0x3b, 900*16);
    pose = imu_tick(rotated + 40);
    assert(pose.valid && pose.reference == steady && fabsf(pose.yaw_deg - (260 - 36)) < 0.02f);
    imu_i16(0x3b, 32767);
    assert(!imu_tick(rotated + 80).valid);
    imu_i16(0x3b, 100*16);
    pose = imu_tick(rotated + 120);
    assert(pose.valid && pose.reference == steady + 1 && pose.yaw_deg == 0);
    for (unsigned ms = rotated + 160; ms <= rotated + 1120; ms += 40) pose = imu_tick(ms);
    assert(fabsf(pose.yaw_deg - 260) < 0.02f);
    const unsigned flicked = rotated + 1120;
    /* Repeated sensor timestamps do not refresh or integrate pose. */
    assert(warhog_board_sample_pose(flicked + 80, &pose) == ESP_OK && pose.sample_ms == flicked);
    assert(warhog_board_sample_pose(flicked + 280, &pose) == ESP_OK && pose.valid &&
           pose.sample_ms == flicked && fabsf(pose.yaw_deg - 260) < 0.02f);
    assert(warhog_board_sample_pose(flicked + 760, &pose) == ESP_OK && !pose.valid);
    assert(warhog_board_sample_pose(flicked + 1080, &pose) == ESP_ERR_TIMEOUT && !pose.valid);
    assert(!imu_tick(flicked + 2120).valid);
    fake_imu_read_result = ESP_FAIL;
    assert(warhog_board_sample_pose(flicked + 2360, &pose) == ESP_FAIL && !pose.valid);
    fake_imu_read_result = ESP_OK;
    fake_imu_fail_write = 8;
    assert(warhog_board_stop_pose() == ESP_FAIL);
    fake_imu_fail_write = 0;
    assert(warhog_board_stop_pose() == ESP_OK && fake_imu_registers[8] == 0);
}

static void pose_zero_rate_contracts(void) {
    /* Six raw channels from this board while moving and then resting face up. */
    const int moving[][6] = {
        {720,-2153,-7588,221,582,-100}, {544,-2064,-7337,780,267,-8},
        {88,-2146,-7199,-1395,478,-62}, {281,-2140,-7231,1130,754,33},
        {239,-2110,-7633,395,232,13}, {520,-2143,-8027,455,179,-162},
        {928,-1619,-7560,2208,-974,-914}, {24,-1663,-7045,-649,792,691}
    };
    const int resting[][6] = {
        {192,307,-7942,651,396,-49}, {196,310,-7937,648,398,-44},
        {202,303,-7941,650,398,-46}, {201,308,-7939,651,397,-43},
        {194,308,-7941,652,391,-46}, {195,305,-7938,652,396,-42},
        {198,314,-7948,660,396,-44}, {194,316,-7943,655,390,-46}
    };
    memset(&tracking, 0, sizeof(tracking));
    previous_bias = (vector_t){0};
    have_bias = false;
    unsigned ms = 0;
    for (unsigned i = 0; i < 96; ++i) {
        const int* xyz = i < 48 ? moving[i % 8] : resting[i % 8];
        vector_t a = {xyz[0]/8192.f, xyz[1]/8192.f, xyz[2]/8192.f};
        vector_t g = {xyz[3]/64.f, xyz[4]/64.f, xyz[5]/64.f};
        update_pose(a, g, ms += 40, 0.04f);
        if (i < 68) assert(!tracking.value.valid);
    }
    assert(tracking.value.valid && tracking.value.incline_deg < 4);
    assert(fabsf(tracking.bias.x - 10.2f) < 0.1f && fabsf(tracking.bias.y - 6.2f) < 0.1f);
    assert(fabsf(remainderf(tracking.value.yaw_deg, 360)) < 0.1f);

    /* With the offset measured, a lost reference is replaced on the next reading: upright,
     * in the middle of a steady pan, which the first zero could never have accepted. */
    const vector_t bias = previous_bias;
    const uint32_t zero = tracking.value.reference;
    memset(&tracking, 0, sizeof(tracking));
    for (unsigned i = 0; i < 32; ++i) {
        update_pose((vector_t){1,0,0}, add(bias, (vector_t){8,0,0}), ms += 40, i ? 0.04f : 0);
        assert(tracking.value.valid && tracking.value.reference == zero + 1);
    }
    assert(fabsf(tracking.value.yaw_deg - (360 - 31 * 8 * 0.04f)) < 0.01f);
    assert(fabsf(tracking.value.incline_deg - 90) < 0.01f);
    /* An 8 degrees/s pan is not rest, and the offset is the one measured flat. */
    assert(previous_bias.x == bias.x && previous_bias.y == bias.y && previous_bias.z == bias.z);

    /* Left on a surface, a warmed-up sensor reads a little under half a degree/s off the offset in use.
     * Within a second the offset follows it and the heading stops creeping. */
    const vector_t warm = add(bias, (vector_t){0.4f, -0.3f, 0.2f});
    for (unsigned i = 0; i < 24; ++i) update_pose((vector_t){1,0,0}, warm, ms += 40, 0.04f);
    assert(fabsf(previous_bias.x - warm.x) < 0.001f && fabsf(previous_bias.y - warm.y) < 0.001f &&
           fabsf(previous_bias.z - warm.z) < 0.001f);
    assert(tracking.value.reference == zero + 1);
    const float settled = tracking.value.yaw_deg;
    for (unsigned i = 0; i < 250; ++i) update_pose((vector_t){1,0,0}, warm, ms += 40, 0.04f);
    assert(fabsf(tracking.value.yaw_deg - settled) < 0.01f);
    /* A hand is never that steady. Tremor of 1.5 degrees/s leaves the offset alone. */
    for (unsigned i = 0; i < 100; ++i) {
        const float shake = i % 2 ? 1.5f : -1.5f;
        update_pose((vector_t){1,0,0}, add(warm, (vector_t){0, shake, 0}), ms += 40, 0.04f);
    }
    assert(fabsf(previous_bias.y - warm.y) < 0.001f);
    /* Nor is a slow, even pan about gravity an offset, however steady it is. */
    const float before_pan = tracking.value.yaw_deg;
    for (unsigned i = 0; i < 100; ++i)
        update_pose((vector_t){1,0,0}, add(warm, (vector_t){1.5f, 0, 0}), ms += 40, 0.04f);
    assert(fabsf(previous_bias.x - warm.x) < 0.001f);
    assert(fabsf(remainderf(tracking.value.yaw_deg - (before_pan - 100 * 1.5f * 0.04f), 360)) < 0.02f);
    /* A slow tilt moves gravity, which a still unit does not. */
    for (unsigned i = 0; i < 100; ++i) {
        const float tilt = i * (0.04f * 1.5f / 57.29578f);
        update_pose((vector_t){cosf(tilt), sinf(tilt), 0}, add(warm, (vector_t){0, 0, 1.5f}), ms += 40, 0.04f);
    }
    assert(fabsf(previous_bias.z - warm.z) < 0.001f);

    /* An offset handed in from before a restart spares the flat second in any posture.
     * It never replaces one measured here, and a value no gyro rests at is refused. */
    float handed[3] = {9, 9, 9}, known[3] = {0, 0, 0};
    warhog_board_set_pose_bias(handed);
    assert(warhog_board_pose_bias(known) && known[0] == previous_bias.x && known[0] != 9);
    memset(&tracking, 0, sizeof(tracking));
    previous_bias = (vector_t){0};
    have_bias = false;
    assert(!warhog_board_pose_bias(known));
    warhog_board_set_pose_bias(NULL);
    handed[1] = 40;
    warhog_board_set_pose_bias(handed);
    handed[1] = NAN;
    warhog_board_set_pose_bias(handed);
    assert(!have_bias);
    handed[1] = -6.25f;
    warhog_board_set_pose_bias(handed);
    assert(warhog_board_pose_bias(known) && known[0] == 9 && known[1] == -6.25f && known[2] == 9);
    update_pose((vector_t){0.6f,0.8f,0}, (vector_t){9, -6.25f, 9}, ms += 40, 0);
    assert(tracking.value.valid && tracking.value.reference == zero + 2 && tracking.value.yaw_deg == 0);

    memset(&tracking, 0, sizeof(tracking));
    previous_bias = (vector_t){0};
    have_bias = false;
    for (unsigned i = 0; i < 32; ++i) {
        update_pose((vector_t){0,0,-1}, (vector_t){0,0,8}, ms += 40, 0.04f);
        assert(!tracking.value.valid);
    }
    for (unsigned i = 0; i < 32; ++i) {
        const float tilt = i * (0.04f * 8 / 57.29578f);
        update_pose((vector_t){sinf(tilt),0,-cosf(tilt)}, (vector_t){0,8,0}, ms += 40, 0.04f);
        assert(!tracking.value.valid);
    }
}

static void walk_ticks(uint64_t *ms, unsigned count, vector_t accel, vector_t gyro) {
    for (unsigned i = 0; i < count; ++i) update_pose(accel, gyro, *ms += 20, 0.02f);
}

static void walking_pose_contracts(void) {
    uint64_t ms = 100;
    memset(&tracking, 0, sizeof(tracking));
    previous_bias = (vector_t){0};
    have_bias = true;
    const vector_t still = {0,0,0}, gravity = {0,0,-1};
    /* A moving start cannot establish rest. An in-place pan and pure tilt cannot align a walk. */
    walk_ticks(&ms, 40, gravity, (vector_t){0,0,25});
    assert(!tracking.walk.anchored && !tracking.value.walk_reference);
    walk_ticks(&ms, 40, gravity, still);
    assert(tracking.walk.anchored && !tracking.value.walk_reference);
    for (unsigned i = 1; i <= 50; ++i) {
        float angle = i * 0.02f;
        walk_ticks(&ms, 1, (vector_t){0,-sinf(angle),-cosf(angle)}, (vector_t){57.29578f,0,0});
    }
    for (int i = 49; i >= 0; --i) {
        float angle = i * 0.02f;
        walk_ticks(&ms, 1, (vector_t){0,-sinf(angle),-cosf(angle)}, (vector_t){-57.29578f,0,0});
    }
    walk_ticks(&ms, 40, gravity, still);
    assert(!tracking.walk.moving && !tracking.value.walk_reference);
    /* The first walk is along sensor X after a pan, independent of how the IMU is mounted. */
    const float yaw = tracking.value.yaw_deg / 57.2957795f;
    walk_ticks(&ms, 30, (vector_t){0.2f,0,-1}, still);
    walk_ticks(&ms, 30, (vector_t){-0.2f,0,-1}, still);
    walk_ticks(&ms, 40, gravity, still);
    const uint32_t reference = tracking.value.walk_reference;
    const float leg = 9.80665f * 0.2f * 0.6f * 0.6f;
    assert(reference && !tracking.walk.moving);
    assert(fabsf(tracking.value.forward_m - cosf(yaw) * leg) < 0.02f);
    assert(fabsf(tracking.value.right_m - sinf(yaw) * leg) < 0.02f);
    assert(fabsf(tracking.value.up_m) < 0.005f);
    /* Moving right and upward while level changes both horizontal and vertical displacement. */
    walk_ticks(&ms, 30, (vector_t){0,0.2f,-1.1f}, still);
    walk_ticks(&ms, 30, (vector_t){0,-0.2f,-0.9f}, still);
    walk_ticks(&ms, 40, gravity, still);
    assert(tracking.value.walk_reference == reference);
    assert(fabsf(tracking.value.forward_m - (cosf(yaw) - sinf(yaw)) * leg) < 0.02f);
    assert(fabsf(tracking.value.right_m - (sinf(yaw) + cosf(yaw)) * leg) < 0.02f);
    assert(fabsf(tracking.value.up_m - 0.5f * leg) < 0.01f);
    const warhog_pose_t parked = tracking.value;
    walk_ticks(&ms, 300, gravity, (vector_t){0,0,45});
    assert(tracking.value.forward_m == parked.forward_m && tracking.value.up_m == parked.up_m);
    /* An undersampled step ends only translation. A still/forward departure establishes a fresh origin. */
    update_pose(gravity, still, ms += 140, 0.14f);
    assert(tracking.value.reference == parked.reference && !tracking.value.walk_reference);
    walk_ticks(&ms, 40, gravity, still);
    walk_ticks(&ms, 40, (vector_t){0,-0.2f,-1}, still);
    assert(tracking.value.walk_reference && tracking.value.walk_reference != reference);
    /* Without a stop even measured, bounded walking accelerations eventually lose their reference. */
    for (unsigned i = 0; i < 380; ++i)
        walk_ticks(&ms, 1, (vector_t){0,0,-1.0f + 0.12f * sinf(i * 0.23f)}, still);
    assert(!tracking.value.walk_reference && !tracking.walk.anchored);
    walk_ticks(&ms, 40, gravity, still);
    walk_ticks(&ms, 40, (vector_t){0.2f,0,-1}, still);
    assert(tracking.value.walk_reference);
    walk_ticks(&ms, 1, (vector_t){4,0,-1}, still);
    assert(!tracking.value.walk_reference && !tracking.walk.anchored);
}

static void walking_transport_contracts(void) {
    assert(warhog_board_stop_pose() == ESP_OK);
    uint64_t ms = 50000;
    memset(fake_imu_registers + 0x35, 0, 12);
    imu_i16(0x39, -8192);
    imu_tick(ms);
    for (unsigned i = 0; i < 80; ++i) imu_tick(ms += 20);
    imu_i16(0x35, 1638); // Accelerate forward at 0.2 g for 0.6 s.
    warhog_pose_t pose = {0};
    for (unsigned i = 0; i < 30; ++i) pose = imu_tick(ms += 20);
    assert(pose.walk_reference);
    const uint32_t walk = pose.walk_reference;
    const float coast_start = pose.forward_m;
    imu_i16(0x35, 0); // One second of steady travel still covers about 1.18 m.
    for (unsigned i = 0; i < 50; ++i) pose = imu_tick(ms += 20);
    assert(pose.walk_reference == walk && fabsf(pose.forward_m - coast_start - 1.177f) < 0.02f);
    imu_i16(0x35, -1638);
    for (unsigned i = 0; i < 30; ++i) pose = imu_tick(ms += 20);
    imu_i16(0x35, 0);
    const float stopped = pose.forward_m;
    for (unsigned i = 0; i < 50; ++i) pose = imu_tick(ms += 20);
    assert(pose.walk_reference == walk && fabsf(pose.forward_m - stopped) < 0.01f);

    // Turn the handset right, then take another leg along its sensor X.
    // The leg now contributes to rightward displacement in the original frame.
    imu_i16(0x3f, 90 * 16);
    for (unsigned i = 0; i < 50; ++i) pose = imu_tick(ms += 20);
    assert(fabsf(pose.yaw_deg - 90) < 0.02f);
    imu_i16(0x3f, 0);
    imu_i16(0x35, 1638);
    for (unsigned i = 0; i < 30; ++i) pose = imu_tick(ms += 20);
    imu_i16(0x35, -1638);
    for (unsigned i = 0; i < 30; ++i) pose = imu_tick(ms += 20);
    assert(pose.walk_reference == walk && fabsf(pose.forward_m - stopped) < 0.02f);
    assert(fabsf(pose.right_m - 0.706f) < 0.02f && fabsf(pose.up_m) < 0.005f);
    imu_i16(0x35, 0);

    // The IMU is unavailable. Translation expires before any new conversion arrives.
    fake_mutex_busy = true;
    assert(imu_tick(ms + 100).walk_reference == walk);
    const warhog_pose_t held = imu_tick(ms + 101);
    assert(held.valid && held.reference == pose.reference && !held.walk_reference);
    fake_mutex_busy = false;
    pose = imu_tick(ms + 120);
    assert(pose.valid && pose.reference == held.reference && !pose.walk_reference);
    assert(warhog_board_stop_pose() == ESP_OK);
}

/* A row of the frame under test, in the panel's byte order. Rows are asked for in order. */
static unsigned live_rows_asked, live_row_due;
static void live_row(void *context, unsigned row, uint16_t *out) {
    const uint16_t *frame = context;
    assert(row < WARHOG_SCREEN_HEIGHT && row == live_row_due);
    ++live_rows_asked;
    ++live_row_due;
    for (unsigned x = 0; x < WARHOG_SCREEN_WIDTH; ++x) {
        const uint16_t rgb = frame[row * WARHOG_SCREEN_WIDTH + x];
        out[x] = (uint16_t)((rgb << 8) | (rgb >> 8));
    }
}

static void live_display_contracts(void) {
    static uint16_t frame[WARHOG_SCREEN_HEIGHT * WARHOG_SCREEN_WIDTH];
    const size_t full_frame = WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT;
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    for (size_t i = 0; i < full_frame; ++i) frame[i] = (uint16_t)(7 * i + 3);
    const unsigned all = WARHOG_SCREEN_HEIGHT;
    assert(warhog_board_present_live(NULL, frame, 0, all) == ESP_ERR_INVALID_ARG);
    /* Every row is asked for once and lands where the page's own transfer puts it. */
    live_rows_asked = live_row_due = 0;
    assert(warhog_board_present_live(live_row, frame, 0, all) == ESP_OK && fake_bitmap_pixels == full_frame);
    assert(live_rows_asked == WARHOG_SCREEN_HEIGHT);
    check_panel_pixels(frame);
    /* The controller is left as the page's transfers expect it. */
    assert(!fake_swap_xy && !fake_mirror_x && !fake_mirror_y);
    /* A picture is sent whole every time, changed or not, in transfers of one buffer. */
    live_row_due = 0;
    assert(warhog_board_present_live(live_row, frame, 0, all) == ESP_OK && fake_bitmap_pixels == 2 * full_frame);
    assert(fake_bitmap_count == 2 * (NATIVE_HEIGHT / STRIP_ROWS));

    /* Part of a frame: only its rows are asked for and sent, in as few transfers as hold
     * them, and the rows either side stay as the panel had them. */
    static uint16_t changed[WARHOG_SCREEN_HEIGHT * WARHOG_SCREEN_WIDTH], expected[WARHOG_SCREEN_HEIGHT * WARHOG_SCREEN_WIDTH];
    enum { live_rows = NATIVE_WIDTH * STRIP_ROWS / WARHOG_SCREEN_WIDTH };
    const unsigned ranges[][2] = {{36, 200}, {0, 1}, {all - 1, all}, {7, 7 + live_rows}, {7, 8 + live_rows}, {0, all}};
    for (size_t range = 0; range < sizeof(ranges) / sizeof(ranges[0]); ++range) {
        const unsigned first = ranges[range][0], end = ranges[range][1];
        memcpy(expected, frame, sizeof(expected));
        for (size_t i = 0; i < full_frame; ++i) changed[i] = (uint16_t)(frame[i] + 1 + range);
        memcpy(expected + first * WARHOG_SCREEN_WIDTH, changed + first * WARHOG_SCREEN_WIDTH,
               (end - first) * WARHOG_SCREEN_WIDTH * sizeof(uint16_t));
        fake_bitmap_pixels = 0;
        fake_bitmap_count = live_rows_asked = 0;
        live_row_due = first;
        assert(warhog_board_present_live(live_row, changed, first, end) == ESP_OK);
        assert(live_rows_asked == end - first && fake_bitmap_pixels == (end - first) * WARHOG_SCREEN_WIDTH);
        assert(fake_bitmap_count == (end - first + live_rows - 1) / live_rows);
        check_panel_pixels(expected);
        assert(!fake_swap_xy && !fake_mirror_x && !fake_mirror_y);
        memcpy(frame, expected, sizeof(expected));
    }
    /* This panel is 4:3, so a picture has all of it. */
    fake_bitmap_pixels = 0;
    live_row_due = 36;
    const warhog_picture_t picture = warhog_board_picture();
    assert(picture.frame_width == WARHOG_SCREEN_WIDTH && picture.width == WARHOG_SCREEN_WIDTH &&
           picture.height == WARHOG_SCREEN_HEIGHT);
    assert(warhog_board_present_picture(live_row, frame, 36, 200) == ESP_OK);
    assert(fake_bitmap_pixels == (200 - 36) * WARHOG_SCREEN_WIDTH);
    check_panel_pixels(frame);
    /* Rows that are not on the panel, or none, are refused before anything is sent. */
    fake_bitmap_pixels = 0;
    live_rows_asked = 0;
    assert(warhog_board_present_live(live_row, frame, 10, 10) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_present_live(live_row, frame, 11, 10) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_present_live(live_row, frame, 0, all + 1) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_present_live(live_row, frame, all, all + 1) == ESP_ERR_INVALID_ARG);
    assert(!live_rows_asked && !fake_bitmap_pixels);

    /* It keeps no history. The page that follows is sent whole once and compared after that. */
    frame[5] ^= 1;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);
    check_panel_pixels(frame);
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);
    /* So is the page that follows part of a frame. */
    live_row_due = 100;
    assert(warhog_board_present_live(live_row, frame, 100, 101) == ESP_OK);
    fake_bitmap_pixels = 0;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == full_frame);
    /* A failed transfer is reported with the controller put back, and the next frame is whole. */
    fake_bitmap_result = ESP_FAIL;
    live_row_due = 0;
    assert(warhog_board_present_live(live_row, frame, 0, all) == ESP_FAIL);
    assert(!fake_swap_xy && !fake_mirror_x && !fake_mirror_y);
    fake_bitmap_result = ESP_OK;
    fake_bitmap_pixels = 0;
    frame[77] ^= 9;
    live_row_due = 0;
    assert(warhog_board_present_live(live_row, frame, 0, all) == ESP_OK && fake_bitmap_pixels == full_frame);
    check_panel_pixels(frame);
    /* A controller that refuses the turn sends nothing. */
    fake_panel_command_result = ESP_FAIL;
    fake_bitmap_pixels = 0;
    live_row_due = 0;
    assert(warhog_board_present_live(live_row, frame, 0, all) == ESP_FAIL && fake_bitmap_pixels == 0);
    fake_panel_command_result = ESP_OK;
}

int main(void) {
    onboard_probe_contracts();
    touch_report_contracts();
    display_power_contracts();
    display_update_contracts();
    live_display_contracts();
    delayed_display_completion();
    uart_contracts();
    ddc_contracts();
    battery_contracts();
    battery_gauge_contracts();
    battery_filter_settles();
    pose_contracts();
    pose_zero_rate_contracts();
    walking_pose_contracts();
    walking_transport_contracts();
    puts("Board transport, display power, battery and IMU pose contracts passed");
    return 0;
}
