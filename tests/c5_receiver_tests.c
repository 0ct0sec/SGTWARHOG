#undef NDEBUG
#include <assert.h>
#include <string.h>

#include "c5_receiver.h"
#include "c5_receiver_fake.h"

enum { capacity = 16380, gain_register = 0x600a702c, owner_register = 0x60095004 };
volatile uint32_t warhog_c5_iq_buffer[capacity + 4];

static uint32_t owner = 0xf8a;
static uint32_t trims[2] = {0xa7, 0xf2};
static unsigned limit, applied_gain, wide_mode, tuned_mhz, clock_setting, filter_setting;
static bool manual, warm_start, reject_startup, stopped, deinitialized, phy_log_quiet;
static enum { complete, incomplete, overrun } result;

int nvs_flash_init(void) {
    return ESP_OK;
}
int esp_event_loop_create_default(void) {
    return ESP_ERR_INVALID_STATE;
}
int esp_wifi_init(const wifi_init_config_t *config) {
    assert(config);
    return ESP_OK;
}
int esp_wifi_set_storage(int storage) {
    assert(storage == WIFI_STORAGE_RAM);
    return ESP_OK;
}
int esp_wifi_set_mode(int mode) {
    assert(mode == WIFI_MODE_NULL);
    return ESP_OK;
}
int esp_wifi_start(void) {
    return reject_startup ? 17 : ESP_OK;
}
int esp_wifi_set_ps(int mode) {
    assert(mode == WIFI_PS_NONE);
    return ESP_OK;
}
static wifi_promiscuous_cb_t on_frame;
int esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t callback) {
    on_frame = callback;
    return ESP_OK;
}
int esp_wifi_set_promiscuous(bool enable) {
    assert(enable && on_frame); // The counter is in place before the first frame can arrive.
    return ESP_OK;
}
// One received frame: its first byte, its transmitter's last byte, its level and length.
static void hear(uint8_t first, uint8_t sender, int rssi, unsigned length) {
    static union {
        wifi_promiscuous_pkt_t packet;
        uint8_t bytes[sizeof(wifi_promiscuous_pkt_t) + 32];
    } frame;
    memset(&frame, 0, sizeof(frame));
    frame.packet.rx_ctrl.rssi = rssi;
    frame.packet.rx_ctrl.sig_len = length;
    frame.packet.payload[0] = first;
    const uint8_t address[6] = {2, 1, 2, 3, 4, sender};
    memcpy(frame.packet.payload + 10, address, sizeof(address));
    on_frame(&frame, 0);
}
int esp_wifi_set_channel(int channel, int secondary) {
    assert(channel == 1 && secondary == WIFI_SECOND_CHAN_NONE);
    return ESP_OK;
}
int esp_wifi_stop(void) {
    stopped = true;
    return ESP_OK;
}
int esp_wifi_deinit(void) {
    deinitialized = true;
    return ESP_OK;
}
void modem_clock_module_enable(int module) {
    assert(module == PERIPH_BT_MODULE);
    warm_start = true;
}
void esp_log_level_set(const char *tag, int level) {
    phy_log_quiet = !strcmp(tag, "phy") && level == ESP_LOG_WARN;
}
const char *esp_err_to_name(int err) {
    (void)err;
    return "mock error";
}
void fake_log(const char *tag, const char *format, ...) {
    (void)tag;
    (void)format;
}
void esp_rom_delay_us(unsigned us) {
    (void)us;
}
static int64_t clock_us;
int64_t esp_timer_get_time(void) {
    return clock_us;
}

uint32_t fake_register_read(unsigned address) {
    if (address == gain_register)
        return limit << 8;
    assert(address == owner_register);
    return owner;
}

void fake_register_write(unsigned address, uint32_t value) {
    assert(address == owner_register);
    owner = value;
}

void phy_stop_tx_tone(unsigned stop) {
    assert(stop == 1);
}
void phy_pbus_workmode(void) {}
void phy_pbus_xpd_tx_off(void) {}
void phy_pbus_xpd_rx_on(unsigned enable) {
    assert(enable == 1);
}
void phy_set_rxclk_en(unsigned enable) {
    assert(enable == 1);
}
void phy_set_chanfreq(unsigned mhz, unsigned mode) {
    assert(!manual);
    tuned_mhz = mhz;
    wide_mode = mode;
    limit = mhz >= 5000 ? 45 : 70;
}

void force_rx_gain(unsigned enable, unsigned index, unsigned table) {
    assert(table == 0);
    manual = enable != 0;
    applied_gain = index;
}

unsigned phy_chip_i2c_readReg(unsigned block, unsigned host, unsigned reg) {
    assert(block == 0x67 && host == 1 && (reg == 6 || reg == 7));
    return trims[reg - 6];
}

void phy_i2c_writeReg(unsigned block, unsigned host, unsigned reg, unsigned value) {
    assert(block == 0x67 && host == 1 && (reg == 6 || reg == 7));
    trims[reg - 6] = value;
}

void adctrig(unsigned last_word, unsigned source, unsigned trigger, unsigned clock,
             unsigned option4, unsigned option5, unsigned option6, unsigned option7,
             unsigned option8) {
    assert(last_word < capacity && source == 0 && trigger == 0);
    assert(!(option4 | option5 | option6 | option7 | option8));
    assert(owner == 0xf8a);
    assert((trims[0] & ~63u) == 0x80 && (trims[1] & ~63u) == 0xc0);
    assert((trims[0] & 63u) == (trims[1] & 63u));
    filter_setting = trims[0] & 63u;
    clock_setting = clock;
    owner = 2;
    for (unsigned i = 0; i <= last_word; ++i) {
        if (result == incomplete && i == last_word / 2)
            continue;
        // Include both signed rails, plus an asymmetric complex sample.
        unsigned raw_i = i % 3 == 0 ? 511u : (i % 3 == 1 ? 512u : 153u);
        unsigned raw_q = i % 3 == 0 ? 512u : (i % 3 == 1 ? 511u : 1023u);
        warhog_c5_iq_buffer[i] = (37u << 20) | (raw_q << 10) | raw_i;
    }
    if (result == overrun)
        warhog_c5_iq_buffer[last_word + 1] = 0;
}

int main(void) {
    static uint32_t output[capacity];
    assert(!c5_receiver_capture(output, 1));
    reject_startup = true;
    assert(!c5_receiver_init() && stopped && deinitialized && !warm_start);
    reject_startup = false;
    assert(c5_receiver_init() && warm_start && phy_log_quiet);

    // With nothing watched the matches are beacons. A frame too short to carry a
    // transmitter counts as a frame and no more.
    c5_heard_t heard;
    c5_receiver_heard(&heard);
    assert(!heard.frames && !heard.matches);
    hear(0x80, 7, -61, 120);
    hear(0x08, 7, -30, 400);
    hear(0x80, 9, -74, 120);
    hear(0x80, 9, -20, 14);
    c5_receiver_heard(&heard);
    assert(heard.frames == 4 && heard.matches == 2 && heard.weakest == -74 && heard.strongest == -61);
    c5_receiver_heard(&heard);
    assert(!heard.frames && !heard.matches); // Each call starts the count again.
    // Nothing is queued without a watch.
    c5_beacon_t taken[40];
    assert(!c5_receiver_beacons(taken, 40));
    // Watching one access point counts and queues its beacons, each with the time it was
    // handed over, and starts the count again. Its data frames and its neighbour's beacons
    // are frames and no more.
    hear(0x80, 9, -74, 120);
    const uint8_t target[6] = {2, 1, 2, 3, 4, 7};
    c5_receiver_watch(target);
    clock_us = 5000;
    hear(0x80, 9, -40, 120);
    hear(0x08, 7, -30, 400);
    hear(0x80, 7, -55, 120);
    clock_us = 107400;
    hear(0x80, 7, -52, 120);
    hear(0x80, 7, -20, 14);
    c5_receiver_heard(&heard);
    assert(heard.frames == 5 && heard.matches == 2 && heard.weakest == -55 && heard.strongest == -52);
    assert(!heard.dropped);
    assert(!c5_receiver_beacons(NULL, 40) && c5_receiver_beacons(taken, 1) == 1);
    assert(taken[0].us == 5000 && taken[0].rssi == -55); // Oldest first, and the rest wait.
    assert(c5_receiver_beacons(taken, 40) == 1 && taken[0].us == 107400 && taken[0].rssi == -52);
    assert(!c5_receiver_beacons(taken, 40));
    // The queue holds 32. While it is full the newest is turned away and counted, and
    // what was queued stays in order.
    for (int i = 0; i < 35; ++i) {
        clock_us = 200000 + i * 102400;
        hear(0x80, 7, -60 - i, 120);
    }
    c5_receiver_heard(&heard);
    assert(heard.matches == 35 && heard.dropped == 3 && heard.weakest == -94);
    assert(c5_receiver_beacons(taken, 8) == 8 && taken[7].rssi == -67);
    hear(0x80, 7, -33, 120); // Room again, behind the 24 still waiting.
    assert(c5_receiver_beacons(taken, 40) == 25 && taken[0].rssi == -68 && taken[23].rssi == -91);
    assert(taken[23].us == 200000 + 31 * 102400 && taken[24].rssi == -33);
    c5_receiver_heard(&heard);
    assert(heard.matches == 1 && !heard.dropped);
    // A new watch lets go of what the last one queued.
    hear(0x80, 7, -52, 120);
    c5_receiver_watch(target);
    assert(!c5_receiver_beacons(taken, 40));
    hear(0x80, 7, -52, 120);
    c5_receiver_watch(NULL);
    assert(!c5_receiver_beacons(taken, 40));
    hear(0x08, 7, -55, 400);
    hear(0x80, 9, -40, 120);
    c5_receiver_heard(NULL);
    c5_receiver_heard(&heard);
    assert(!heard.frames);
    hear(0x80, 9, -40, 120);
    c5_receiver_heard(&heard);
    assert(heard.frames == 1 && heard.matches == 1 && heard.strongest == -40);
    assert(c5_receiver_frequency_valid(2400) && c5_receiver_frequency_valid(2483));
    assert(c5_receiver_frequency_valid(5150) && c5_receiver_frequency_valid(5895));
    assert(!c5_receiver_tune(2484, 40, -1, 0) && !c5_receiver_tune(5149, 40, -1, 0));
    assert(!c5_receiver_tune(2412, 12, -1, 0) && !c5_receiver_tune(2412, 20, -2, 0));
    assert(!c5_receiver_tune(2412, 20, -1, 12));

    const unsigned rates[] = {4, 8, 10, 20, 40, 80};
    const unsigned widths[] = {11, 20, 40, 48};
    const unsigned expected_trim[] = {60, 12, 12, 0};
    const unsigned automatic[] = {0, 0, 0, 1, 2, 3};
    for (unsigned r = 0; r < 6; ++r) {
        for (unsigned w = 0; w < 5; ++w) {
            unsigned expected = w == 4 ? automatic[r] : w;
            assert(c5_receiver_tune(2412, rates[r], -1, w == 4 ? 0 : widths[w]));
            assert(tuned_mhz == 2412 && wide_mode == (expected >= 2) && !manual);
            assert(c5_receiver_capture(output, capacity));
            assert(clock_setting == 10 - 2 * r && filter_setting == expected_trim[expected]);
            assert(trims[0] == 0xa7 && trims[1] == 0xf2 && owner == 0xf8a);
        }
    }
    assert(output[0] == ((37u << 20) | (511u << 10) | 512u));
    assert(output[1] == ((37u << 20) | (512u << 10) | 511u));
    assert(output[capacity - 1] == ((37u << 20) | (153u << 10) | 1023u));
    assert(!c5_receiver_capture(output, 0) && !c5_receiver_capture(output, capacity + 1));
    assert(!c5_receiver_capture(NULL, 16));
    assert(c5_receiver_tune(5181, 40, 69, 0));
    assert(tuned_mhz == 5181 && manual && applied_gain == 45 && c5_receiver_gain_max() == 45);
    assert(c5_receiver_tune(5181, 40, 10, 11) && applied_gain == 10);

    result = incomplete;
    output[0] = 0xdeadbeef;
    assert(!c5_receiver_capture(output, 64) && output[0] == 0xdeadbeef);
    assert(trims[0] == 0xa7 && trims[1] == 0xf2 && owner == 0xf8a);
    result = complete;
    assert(c5_receiver_capture(output, 1));
    result = overrun;
    assert(!c5_receiver_capture(output, capacity));
    assert(trims[0] == 0xa7 && trims[1] == 0xf2 && owner == 0xf8a);
    result = complete;
    assert(!c5_receiver_capture(output, 1));
    assert(c5_receiver_tune(2412, 80, -1, 0) && c5_receiver_capture(output, 1));
    return 0;
}
