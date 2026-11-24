#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "board_fake.h"
#include "../components/warhog_board/warhog_board.c"

static void reset_fake(void) {
    free(dma_strip); dma_strip = NULL;
    free(last_presented); last_presented = NULL;
    init_attempted = false;
    fake_delayed_ticks = fake_i2c_init_count = fake_i2c_reset_count = 0;
    memset(fake_i2c_probe_failures, 0, sizeof(fake_i2c_probe_failures));
    fake_i2c_initial_probe_error = ESP_ERR_NOT_FOUND;
    fake_i2c_reset_result = ESP_OK;
    fake_mutex_busy = false;
    fake_lock_calls = fake_unlock_calls = 0;
    fake_event_count = fake_queue_resets = fake_uart_install_count = fake_uart_queue_capacity = 0;
    fake_uart_read_count = fake_uart_flush_count = fake_uart_timeout = 0;
    fake_uart_result = 4; fake_uart_during_read_event = fake_uart_during_flush_event = -1;
    fake_uart_flush_result = ESP_OK;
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

static void uart_contracts(void) {
    uint8_t data[256];
    reset_fake();
    assert(warhog_board_gps_uart_read(data, sizeof(data), 30) == WARHOG_GPS_READ_ERROR);
    assert(warhog_board_gps_uart_init(1199) == ESP_ERR_INVALID_ARG);
    assert(fake_uart_install_count == 0);
    assert(warhog_board_gps_uart_init(9600) == ESP_OK);
    assert(fake_uart_install_count == 1 && fake_uart_queue_capacity == GPS_UART_EVENT_COUNT);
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
    reset_fake();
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
    fake_mutex_busy = true;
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
    assert(fake_lock_calls == fake_unlock_calls + 1); /* one busy attempt */
}

int main(void) {
    onboard_probe_contracts();
    uart_contracts();
    ddc_contracts();
    puts("GPS board transport contracts passed");
    return 0;
}
