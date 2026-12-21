/* The Waveshare ESP32-C5-Touch-LCD-3.5 under the shared board driver. */
#include <assert.h>
#include <stdio.h>
#include "board_fake.h"
#include "../components/warhog_board/warhog_board.c"
#include "../components/warhog_board/board_ws_c5_35.c"
#include "../components/warhog_board/qmi8658.c"
/* Both drivers name their own private enums and steps. */
#include "../components/warhog_board/lc76g.c"

static void reset_fake(void) {
    free(dma_strip); dma_strip = NULL;
    free(last_presented); last_presented = NULL;
    valid_strip_mask = 0;
    init_attempted = first_light_done = panel_may_be_asleep = awaiting_lcd_completion = false;
    init_status = ESP_ERR_INVALID_STATE;
    fake_sending = NULL;
    fake_transfer_done = fake_mutex_busy = false;
    fake_swap_xy = fake_mirror_x = fake_mirror_y = false;
    fake_delayed_ticks = fake_bitmap_count = fake_expander_write_count = 0;
    fake_bitmap_pixels = 0;
    fake_i2c_reset_count = fake_i2c_stops = fake_i2c_held_clocks = 0;
    fake_i2c_clock_pin = PIN_SCL;
    fake_i2c_data_pin = PIN_SDA;
    for (int i = 0; i < 64; ++i) fake_gpio_levels[i] = 1;
    memset(fake_panel_ram, 0xa5, sizeof(fake_panel_ram));
    memset(fake_i2c_speeds, 0, sizeof(fake_i2c_speeds));
    memset(fake_registers, 0, sizeof(fake_registers));
    memset(fake_register_reads, 0, sizeof(fake_register_reads));
    memset(fake_register_result, 0, sizeof(fake_register_result));
    fake_registers[TOUCH_ADDR][0xA3] = 0x64;
    fake_registers[TOUCH_ADDR][0xA4] = 1;
    fake_registers[PMIC_ADDR][0x03] = 0x4A;
    pmic_dev = NULL;
    fake_backlight = 0xff;
}

static void start_contracts(void) {
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    /* Dark first, then known outputs, and the amplifier off at the end. */
    assert(fake_expander_writes[0][0] == CH32_PWM && fake_expander_writes[0][1] == 0);
    assert(fake_expander_write_count == 13 && fake_expander_writes[12][0] == CH32_OUTPUT);
    assert(fake_expander_writes[12][1] == 0x03 && fake_backlight == 0);
    assert(fake_registers[TOUCH_ADDR][0x80] == 12 && fake_registers[TOUCH_ADDR][0xA4] == 0);
    warhog_pose_t pose;
    warhog_board_sample_pose(1000, &pose);
    assert(fake_i2c_speeds[0x6b] == 100000);
    for (int address = 0; address < 128; ++address)
        assert(fake_i2c_speeds[address] == 0 || fake_i2c_speeds[address] == 100000);
    const unsigned ticks = fake_delayed_ticks;
    assert(warhog_board_set_brightness(75) == ESP_OK && fake_backlight == 191);
    assert(fake_delayed_ticks == ticks + FIRST_LIGHT_DELAY_MS);
    assert(warhog_board_set_brightness(50) == ESP_OK && fake_delayed_ticks == ticks + FIRST_LIGHT_DELAY_MS);

    reset_fake();
    fake_registers[TOUCH_ADDR][0xA3] = 0x11;
    assert(warhog_board_init() == ESP_ERR_INVALID_RESPONSE);

    /* The power chip only carries the battery reading. */
    reset_fake();
    fake_registers[PMIC_ADDR][0x03] = 0;
    uint16_t mv;
    assert(warhog_board_init() == ESP_OK && warhog_board_read_battery_mv(&mv) == ESP_ERR_NOT_FOUND);
    uint8_t byte = 0;
    assert(warhog_board_gps_uart_init(9600) == ESP_ERR_NOT_SUPPORTED);
    assert(warhog_board_gps_uart_read(&byte, 1, 0) == WARHOG_GPS_READ_ERROR);
}

static void held_line_contracts(void) {
    reset_fake();
    assert(ws35_free_i2c_lines() == 0 && fake_i2c_stops == 0);
    fake_i2c_held_clocks = 9;
    assert(ws35_free_i2c_lines() == 9 && fake_i2c_stops == 1 && gpio_get_level(PIN_SDA));
    fake_i2c_held_clocks = 1000;
    assert(ws35_free_i2c_lines() == -1 && fake_i2c_stops == 1);
    reset_fake();
    fake_i2c_held_clocks = 18;
    assert(warhog_board_init() == ESP_OK && fake_i2c_held_clocks == 0 && fake_i2c_reset_count == 0);
}

static void card_contracts(void) {
    reset_fake();
    fake_sd_mounts = 0;
    assert(warhog_board_init() == ESP_OK && fake_sd_mounts == 1 && fake_sd_khz == 16000);
    assert(warhog_board_sd_mount() == ESP_OK);
    const unsigned ticks = fake_delayed_ticks;
    reset_fake();
    fake_sd_mounts = 0;
    fake_sd_failures = 2;
    assert(warhog_board_init() == ESP_OK && fake_sd_mounts == 3 && warhog_board_sd_mount() == ESP_OK);
    assert(fake_delayed_ticks == ticks + 600);
    /* No card is not a failure of the board, and the select line stays off the bus. */
    reset_fake();
    fake_sd_mounts = 0;
    fake_sd_failures = 100;
    fake_gpio_levels[PIN_SD_CS] = 0;
    assert(warhog_board_init() == ESP_OK && fake_sd_mounts == 3);
    assert(warhog_board_sd_mount() == ESP_ERR_TIMEOUT && !warhog_board_sd_ready());
    assert(fake_gpio_levels[PIN_SD_CS] == 1);
    fake_sd_failures = 0;
}

/* What the glass shows at a native position: its columns are mirrored in memory. */
static uint16_t shown(unsigned x, unsigned y) { return fake_panel_ram[y][NATIVE_WIDTH - 1 - x]; }

/* The area each shown pixel covers, worked out in full for every channel. The driver
 * may be one step off per blend from its shortened weights. */
static void check_glass(const uint16_t *frame) {
    static const struct { int shift, mask; } channels[] = {{11, 31}, {5, 63}, {0, 31}};
    for (unsigned y = 0; y < 320; ++y) {
        for (unsigned x = 0; x < 480; ++x) {
            const uint16_t wire = shown(NATIVE_WIDTH - 1 - y, x);
            const uint16_t pixel = (uint16_t)(wire << 8 | wire >> 8);
            for (unsigned c = 0; c < 3; ++c) {
                double sum = 0;
                for (unsigned row = y * 3 / 4; row * 4 < y * 3 + 3; ++row) {
                    for (unsigned column = x * 2 / 3; column * 3 < x * 2 + 2; ++column) {
                        const double high = fmin(y * 0.75 + 0.75, row + 1) - fmax(y * 0.75, row);
                        const double wide = fmin((x + 1) / 1.5, column + 1) - fmax(x / 1.5, column);
                        sum += high * wide * (frame[row * 320 + column] >> channels[c].shift & channels[c].mask);
                    }
                }
                const double average = sum / (0.75 / 1.5);
                assert(fabs((pixel >> channels[c].shift & channels[c].mask) - average) < 2.5);
            }
        }
    }
}

static void live_row(void *context, unsigned row, uint16_t *pixels) {
    const uint16_t *frame = context;
    for (unsigned x = 0; x < WARHOG_SCREEN_WIDTH; ++x) {
        const uint16_t rgb = frame[row * WARHOG_SCREEN_WIDTH + x];
        pixels[x] = (uint16_t)(rgb << 8 | rgb >> 8);
    }
}

static unsigned picture_row_due;
static uint16_t picture_pixel(unsigned y, unsigned x) { return (uint16_t)((y * 431 + x) * 40503u >> 2); }
static void picture_row(void *context, unsigned row, uint16_t *pixels) {
    (void)context;
    assert(row == picture_row_due++);
    for (unsigned x = 0; x < 426; ++x) pixels[x] = picture_pixel(row, x);
}

static void picture_contracts(void) {
    static uint16_t frame[WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT];
    const size_t size = WARHOG_SCREEN_WIDTH * WARHOG_SCREEN_HEIGHT, glass = NATIVE_WIDTH * NATIVE_HEIGHT;
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    for (size_t i = 0; i < size; ++i) frame[i] = (uint16_t)(i * 2654435761u >> 11);
    fake_bitmap_pixels = 0;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == glass);
    check_glass(frame);
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == glass);
    frame[0] ^= 1;
    frame[size - 1] ^= 2; /* The last strip has its own history bit. */
    fake_bitmap_pixels = 0;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == 2 * 15 * 4);
    check_glass(frame);

    for (size_t i = 0; i < size; ++i) frame[i] = (uint16_t)~frame[i];
    assert(warhog_board_present_live(live_row, frame, 0, WARHOG_SCREEN_HEIGHT) == ESP_OK);
    check_glass(frame);
    frame[17] ^= 4;
    assert(warhog_board_present(frame) == ESP_OK);
    check_glass(frame);

    /* Rows that split a block are sent with the rest of it and nothing more. */
    for (size_t i = 0; i < size; ++i) frame[i] = (uint16_t)(i * 40503u >> 3);
    memset(fake_panel_ram, 0xa5, sizeof(fake_panel_ram));
    assert(warhog_board_present_live(live_row, frame, 34, 206) == ESP_OK);
    for (unsigned x = 0; x < 480; ++x) {
        assert(shown(NATIVE_WIDTH - 1 - 43, x) == 0xa5a5 && shown(NATIVE_WIDTH - 1 - 276, x) == 0xa5a5);
        const uint16_t first = frame[33 * 320 + x * 2 / 3], last = frame[206 * 320 + x * 2 / 3];
        if (x % 3 == 1) continue;
        assert(shown(NATIVE_WIDTH - 1 - 44, x) == scale_panel_order(first));
        assert(shown(NATIVE_WIDTH - 1 - 275, x) == scale_panel_order(last));
    }
    /* A picture is 4:3 and takes the middle of the glass, pixel for pixel. Nothing
     * beside it is sent, and each row is asked for once. */
    const warhog_picture_t picture = warhog_board_picture();
    const unsigned left = (480 - picture.width) / 2;
    assert(picture.width == 426 && picture.height == 320 && picture.frame_width * 3 == picture.width * 2);
    assert(fabs((double)picture.width / picture.height - 4.0 / 3) < 0.01);
    const unsigned ranges[][2] = {{0, 320}, {48, 267}, {5, 6}, {319, 320}};
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned first = ranges[i][0], end = ranges[i][1];
        memset(fake_panel_ram, 0x5a, sizeof(fake_panel_ram));
        fake_bitmap_pixels = 0;
        picture_row_due = first;
        assert(warhog_board_present_picture(picture_row, NULL, first, end) == ESP_OK);
        assert(picture_row_due == end && fake_bitmap_pixels == (size_t)picture.width * (end - first));
        for (unsigned y = 0; y < 320; ++y)
            for (unsigned x = 0; x < 480; ++x)
                assert(shown(NATIVE_WIDTH - 1 - y, x) ==
                       (y < first || y >= end || x < left || x >= left + picture.width ? 0x5a5a
                                                                                      : picture_pixel(y, x - left)));
    }
    assert(warhog_board_present_picture(NULL, NULL, 0, 320) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_present_picture(picture_row, NULL, 0, 321) == ESP_ERR_INVALID_ARG);
    assert(warhog_board_present_picture(picture_row, NULL, 9, 9) == ESP_ERR_INVALID_ARG);
    /* The page that follows is sent whole. */
    fake_bitmap_pixels = 0;
    assert(warhog_board_present(frame) == ESP_OK && fake_bitmap_pixels == glass);
    check_glass(frame);
    /* One flat colour stays that colour. */
    for (size_t i = 0; i < size; ++i) frame[i] = 0xFFFF;
    assert(warhog_board_present(frame) == ESP_OK);
    for (unsigned y = 0; y < NATIVE_HEIGHT; ++y)
        for (unsigned x = 0; x < NATIVE_WIDTH; ++x) assert(fake_panel_ram[y][x] == 0xFFFF);
}

static void touch_point(unsigned points, unsigned x, unsigned y) {
    uint8_t *report = fake_registers[TOUCH_ADDR] + 0x02;
    report[0] = (uint8_t)points;
    report[1] = (uint8_t)(0x80 | x >> 8); report[2] = (uint8_t)x;
    report[3] = (uint8_t)(y >> 8); report[4] = (uint8_t)y;
}

static void touch_contracts(void) {
    warhog_touch_t touch;
    reset_fake();
    assert(warhog_board_init() == ESP_OK);
    const unsigned reads = fake_register_reads[TOUCH_ADDR];
    touch_point(1, 100, 100);
    /* No finger on the interrupt line: the bus is left alone. */
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 0);
    assert(fake_register_reads[TOUCH_ADDR] == reads);

    fake_gpio_levels[PIN_TOUCH_INT] = 0;
    touch_point(1, 0, 0);
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 1);
    assert(touch.x == 0 && touch.y == WARHOG_SCREEN_HEIGHT - 1);
    touch_point(1, NATIVE_WIDTH - 1, NATIVE_HEIGHT - 1);
    assert(warhog_board_touch_read(&touch) == ESP_OK);
    assert(touch.x == WARHOG_SCREEN_WIDTH - 1 && touch.y == 0);
    touch_point(1, 160, 240);
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.x == 160 && touch.y == 119);
    touch_point(1, NATIVE_WIDTH, 0);
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);
    touch_point(2, 0, 0);
    assert(warhog_board_touch_read(&touch) == ESP_OK && touch.contacts == 2);
    touch_point(3, 0, 0);
    assert(warhog_board_touch_read(&touch) == ESP_ERR_INVALID_RESPONSE);
    touch_point(1, 10, 10);
    fake_register_result[TOUCH_ADDR] = ESP_ERR_TIMEOUT;
    assert(warhog_board_touch_read(&touch) == ESP_ERR_TIMEOUT && touch.contacts == 0);
    fake_mutex_busy = true;
    assert(warhog_board_touch_read(&touch) == ESP_ERR_TIMEOUT);
}

static void battery_contracts(void) {
    uint16_t mv = 123;
    reset_fake();
    fake_registers[PMIC_ADDR][0x30] = 0x04;
    fake_registers[PMIC_ADDR][0x68] = 0x02;
    assert(warhog_board_init() == ESP_OK);
    assert(fake_registers[PMIC_ADDR][0x30] == 0x05 && fake_registers[PMIC_ADDR][0x68] == 0x03);
    fake_registers[PMIC_ADDR][0x34] = 3900 >> 8;
    fake_registers[PMIC_ADDR][0x35] = 3900 & 0xff;
    assert(warhog_board_read_battery_mv(&mv) == ESP_ERR_NOT_FOUND && mv == 123);
    fake_registers[PMIC_ADDR][0x00] = 0x08;
    assert(warhog_board_read_battery_mv(&mv) == ESP_OK && mv == 3900);
    fake_registers[PMIC_ADDR][0x34] = 4972 >> 8;
    fake_registers[PMIC_ADDR][0x35] = 4972 & 0xff;
    assert(warhog_board_read_battery_mv(&mv) == ESP_ERR_INVALID_RESPONSE && mv == 3900);
}

/* An LC76G as measured on the board: it answers a question only while nobody else has
 * had the bus since it was called, and goes quiet until it is sent a byte. */
static struct {
    uint8_t text[12000];
    size_t size, sent;
    uint32_t reg, length, forced_length;
    unsigned called_at, refusals, wakes, longest, said_count;
    char said[16][24];
    bool called, quiet;
} receiver;
static esp_err_t receiver_write(int address, const uint8_t *tx, size_t n) {
    if (receiver.refusals) { --receiver.refusals; return ESP_FAIL; }
    if (address == 0x58) {
        assert(receiver.reg == 0xAA531000 && receiver.length == n && n <= 512);
        if (n == 1 && tx[0] == 0) {
            receiver.quiet = false;
            ++receiver.wakes;
            return ESP_OK;
        }
        assert(n < sizeof(receiver.said[0]) && receiver.said_count < 16);
        memcpy(receiver.said[receiver.said_count], tx, n);
        receiver.said[receiver.said_count++][n] = '\0';
        return ESP_OK;
    }
    assert(address == 0x50);
    if (n == 1) { receiver.called = true; receiver.called_at = fake_unlock_calls; return ESP_OK; }
    assert(n == 8);
    receiver.reg = tx[0] | tx[1] << 8 | tx[2] << 16 | (uint32_t)tx[3] << 24;
    receiver.length = tx[4] | tx[5] << 8 | tx[6] << 16 | (uint32_t)tx[7] << 24;
    return ESP_OK;
}
static esp_err_t receiver_read(int address, uint8_t *rx, size_t n) {
    assert(address == 0x54 && n == receiver.length);
    if (receiver.reg == 0xAA512000) {
        assert(receiver.sent + n <= receiver.size);
        memcpy(rx, receiver.text + receiver.sent, n);
        receiver.sent += n;
        if (n > receiver.longest) receiver.longest = (unsigned)n;
        return ESP_OK;
    }
    assert(n == 4 && (receiver.reg == 0xAA510008 || receiver.reg == 0xAA510004));
    if (!receiver.called || receiver.called_at != fake_unlock_calls) return ESP_FAIL;
    receiver.called = false;
    const uint32_t value = receiver.reg == 0xAA510004 ? 512 : receiver.forced_length ? receiver.forced_length
                         : receiver.quiet ? 0 : (uint32_t)(receiver.size - receiver.sent);
    for (unsigned i = 0; i < 4; ++i) rx[i] = (uint8_t)(value >> 8 * i);
    return ESP_OK;
}
static void receiver_contracts(void) {
    uint8_t data[256];
    reset_fake();
    assert(warhog_board_init() == ESP_OK && warhog_board_gps_is_lc76g());
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    /* Nothing there. The other two addresses are touched, in case it sleeps. */
    fake_i2c_probe_failures[0x50] = 1;
    fake_i2c_initial_probe_error = ESP_ERR_NOT_FOUND;
    const unsigned probes = fake_i2c_probe_count;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_ERR_NOT_FOUND && fake_i2c_probe_count == probes + 3);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);
    fake_receiver_write = receiver_write;
    fake_receiver_read = receiver_read;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_OK && fake_i2c_speeds[0x50] == 100000);
    const unsigned devices = fake_i2c_add_count;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_OK && fake_i2c_add_count == devices);

    /* What piled up before anyone was reading is thrown away: nobody knows its age. */
    for (size_t i = 0; i < sizeof(receiver.text); ++i) receiver.text[i] = (uint8_t)(i * 7);
    receiver.size = 300;
    for (int i = 0; i < 3; ++i) assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    assert(receiver.sent == 300);

    /* From then on text arrives whole, in pieces short enough for touch to get in between. */
    fake_delayed_ticks += 200;
    receiver.size = 600;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_DDC_CHUNK);
    assert(memcmp(data, receiver.text + 300, WARHOG_GPS_DDC_CHUNK) == 0);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_DDC_CHUNK);
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 300 - 2 * WARHOG_GPS_DDC_CHUNK);
    assert(memcmp(data, receiver.text + 300 + 2 * WARHOG_GPS_DDC_CHUNK, 300 - 2 * WARHOG_GPS_DDC_CHUNK) == 0);
    assert(receiver.longest == WARHOG_GPS_DDC_CHUNK);

    /* Then the bus is left alone until the next poll is due. */
    receiver.size = 610;
    const unsigned locks = fake_lock_calls;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0 && fake_lock_calls == locks);
    fake_delayed_ticks += 200;
    assert(warhog_board_gps_ddc_read(data, 4) == 4 && warhog_board_gps_ddc_read(data, sizeof(data)) == 6);

    /* A busy bus loses nothing and is no failure. */
    fake_delayed_ticks += 200;
    receiver.size = 620;
    fake_mutex_busy = true;
    for (int i = 0; i < 20; ++i) assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    fake_mutex_busy = false;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 10);

    /* A quiet receiver is sent a byte, and then talks again. */
    receiver.quiet = true;
    receiver.size = 700;
    for (int i = 0; i < 8; ++i) {
        assert(receiver.wakes == 0);
        fake_delayed_ticks += 200;
        assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    }
    assert(receiver.wakes == 1);
    fake_delayed_ticks += 200;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 80);

    /* It was asked for the two sentences the firmware reads, each request once. */
    static const char *const asked[] = {"$PAIR062,3,0*3D\r\n", "$PAIR062,2,0*3C\r\n", "$PAIR062,1,0*3F\r\n",
                                        "$PAIR062,5,0*3B\r\n", "$PAIR062,0,1*3F\r\n", "$PAIR062,4,1*3B\r\n"};
    assert(receiver.said_count == 6);
    for (unsigned i = 0; i < 6; ++i) assert(strcmp(receiver.said[i], asked[i]) == 0);

    /* A second with a great deal in it is as fresh as any other, and all of it is kept.
     * Under open sky the receiver sent more than the old byte limit allowed. */
    fake_delayed_ticks += 200;
    receiver.size += 3000;
    int kept = 0, reads = 0;
    while (receiver.sent < receiver.size) {
        const int n = warhog_board_gps_ddc_read(data, sizeof(data));
        assert(n > 0 && memcmp(data, receiver.text + receiver.sent - n, (size_t)n) == 0);
        kept += n;
        assert(++reads < 200);
    }
    assert(kept == 3000);

    /* After two seconds with nobody reading, what piled up is old. It is read off and
     * thrown away, so it cannot pass for a fresh position, and the next text is kept. */
    receiver.size += 400;
    fake_delayed_ticks += 2100;
    for (reads = 0; receiver.sent < receiver.size; ++reads) {
        assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
        assert(reads < 200);
    }
    fake_delayed_ticks += 200;
    receiver.size += 90;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 90);
    /* A bus that was busy that long counts the same. */
    fake_mutex_busy = true;
    for (int i = 0; i < 12; ++i) {
        fake_delayed_ticks += 200;
        assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    }
    fake_mutex_busy = false;
    receiver.size += 60;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0 && receiver.sent == receiver.size);
    assert(receiver.said_count == 6);

    /* One miss is forgiven. A receiver that stays away is reported. */
    fake_delayed_ticks += 200;
    receiver.refusals = 1;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    receiver.forced_length = 0xFFFFFFFF;
    for (int i = 0; i < 3; ++i) {
        fake_delayed_ticks += 200;
        assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    }
    fake_delayed_ticks += 200;
    assert(warhog_board_gps_ddc_read(data, sizeof(data)) == WARHOG_GPS_READ_ERROR);

    /* A receiver found again is asked again: it may have lost power in between. */
    receiver.forced_length = 0;
    assert(warhog_board_gps_ddc_init(0x42) == ESP_OK);
    for (int i = 0; i < 8; ++i) {
        fake_delayed_ticks += 200;
        assert(warhog_board_gps_ddc_read(data, sizeof(data)) == 0);
    }
    assert(receiver.said_count == 12 && strcmp(receiver.said[11], asked[5]) == 0);

    /* No u-blox messages and no UART on this board. */
    assert(warhog_board_gps_ddc_write(data, 8) == ESP_ERR_NOT_SUPPORTED);
    assert(warhog_board_gps_uart_init(9600) == ESP_ERR_NOT_SUPPORTED);
    fake_receiver_write = NULL;
}

int main(void) {
    start_contracts();
    held_line_contracts();
    card_contracts();
    picture_contracts();
    touch_contracts();
    battery_contracts();
    receiver_contracts();
    puts("3.5-inch board contracts passed");
    return 0;
}
