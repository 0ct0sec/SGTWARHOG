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
// After the header it carries the sender's clock and its interval between beacons, as a
// beacon and a probe response do, and the receiver gives the noise floor with it.
static uint64_t sender_clock;
static uint16_t sender_interval;
static int noise_floor = -97;
static void hear(uint8_t first, uint8_t sender, int rssi, unsigned length) {
    static union {
        wifi_promiscuous_pkt_t packet;
        uint8_t bytes[sizeof(wifi_promiscuous_pkt_t) + 40];
    } frame;
    memset(&frame, 0, sizeof(frame));
    frame.packet.rx_ctrl.rssi = rssi;
    frame.packet.rx_ctrl.noise_floor = noise_floor;
    frame.packet.rx_ctrl.sig_len = length;
    frame.packet.payload[0] = first;
    const uint8_t address[6] = {2, 1, 2, 3, 4, sender};
    memcpy(frame.packet.payload + 10, address, sizeof(address));
    memcpy(frame.packet.payload + 24, &sender_clock, sizeof(sender_clock));
    memcpy(frame.packet.payload + 32, &sender_interval, sizeof(sender_interval));
    on_frame(&frame, 0);
}
static int mac_channel;
static wifi_country_t allowed = {1, 13, (1u << 1) | (1u << 28)};
int esp_wifi_set_channel(int channel, int secondary) {
    assert(secondary == WIFI_SECOND_CHAN_NONE);
    if (channel == 173)
        return ESP_ERR_INVALID_ARG;
    if (channel == 169)
        return ESP_ERR_INVALID_STATE;
    mac_channel = channel;
    return ESP_OK;
}
int esp_wifi_set_country_code(const char *code, bool ieee80211d) {
    assert(!ieee80211d);
    return strcmp(code, "PL") ? ESP_ERR_INVALID_ARG : ESP_OK;
}
int esp_wifi_set_band_mode(int mode) {
    assert(mode == WIFI_BAND_MODE_AUTO);
    return ESP_OK;
}
int esp_wifi_get_country(wifi_country_t *country) {
    *country = allowed;
    return ESP_OK;
}

static void discovery_test(void) {
    uint8_t channels[c5_max_channels];
    assert(c5_receiver_discovery_channels("XX", channels) == 0);
    assert(c5_receiver_discovery_channels("PL", channels) == 15);
    assert(channels[0] == 1 && channels[12] == 13 && channels[13] == 36 && channels[14] == 177);
    allowed.nchan = 14;
    allowed.wifi_5g_channel_mask = 0;
    assert(c5_receiver_discovery_channels("PL", channels) == c5_max_channels);
    assert(channels[13] == 14 && channels[41] == 177);
    assert(c5_receiver_listen(173) == c5_channel_rejected);
    assert(c5_receiver_listen(169) == c5_listen_failed);
    assert(c5_receiver_listen(36) == c5_listening && mac_channel == 36);
    union {
        wifi_promiscuous_pkt_t packet;
        uint8_t bytes[sizeof(wifi_promiscuous_pkt_t) + 99];
    } buf = {0};
    wifi_promiscuous_pkt_t *p = &buf.packet;
    p->rx_ctrl.rssi = -67;
    p->rx_ctrl.channel = 36;
    p->payload[0] = 0x80;
    const uint8_t addr[] = {2, 1, 2, 3, 4, 5};
    memcpy(p->payload + 10, addr, 6);
    memcpy(p->payload + 16, addr, 6);
    p->payload[34] = 1;
    const uint8_t ies[] = {0, 3, 'a', 'b', 'c', 61, 1, 36};
    memcpy(p->payload + 36, ies, sizeof(ies));
    p->rx_ctrl.dump_len = 36 + sizeof(ies);
    p->rx_ctrl.sig_len = p->rx_ctrl.dump_len + 4;
    c5_network_t ap;
    on_frame(p, WIFI_PKT_MISC); // No payload is promised for a miscellaneous packet.
    p->payload[43] = 40;
    on_frame(p, WIFI_PKT_MGMT); // Adjacent-channel bleed.
    p->payload[43] = 36;
    --p->rx_ctrl.dump_len;
    on_frame(p, WIFI_PKT_MGMT); // The delivered body ends in a truncated element.
    ++p->rx_ctrl.dump_len;
    p->rx_ctrl.channel = 40;
    on_frame(p, WIFI_PKT_MGMT); // Frame from the previous dwell.
    p->rx_ctrl.channel = 36;
    assert(!c5_receiver_next_network(&ap));
    on_frame(p, WIFI_PKT_MGMT);
    assert(c5_receiver_next_network(&ap) && !memcmp(ap.bssid, addr, 6) &&
           !strcmp(ap.ssid, "abc") && ap.channel == 36 && ap.rssi == -67);
    p->payload[37] = 0;
    p->rx_ctrl.dump_len = 38;
    p->rx_ctrl.sig_len = 42;
    on_frame(p, WIFI_PKT_MGMT);
    assert(c5_receiver_next_network(&ap) && !ap.ssid[0]); // Hidden SSID is still a valid pick.
    on_frame(p, WIFI_PKT_MGMT);
    c5_receiver_end_discovery();
    assert(mac_channel == 1 && !c5_receiver_next_network(&ap));
    on_frame(p, WIFI_PKT_MGMT);
    assert(!c5_receiver_next_network(&ap));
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
    assert(taken[0].kind == c5_frame_beacon && taken[0].noise == -97);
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
    // A beacon carries the access point's clock and its interval between beacons, in
    // units of 1,024 microseconds. It is queued with its place on that schedule: the
    // interval, the number of its slot and how far into the slot it was stamped.
    c5_receiver_watch(target);
    sender_interval = 100;
    sender_clock = 1234ull * 102400 + 785;
    noise_floor = -96;
    clock_us = 9000000;
    hear(0x80, 7, -60, 398);
    // A probe response from the watched address is queued as a reading, marked as what it
    // is, and has no place on the schedule. A neighbour's is a frame and no more.
    clock_us = 9040000;
    hear(0x50, 7, -61, 472);
    hear(0x50, 9, -40, 472);
    // A beacon whose body stops short of the interval gives no schedule: 38 bytes is the
    // least that holds one, with its four bytes of check sequence.
    sender_clock += 102400;
    hear(0x80, 7, -62, 37);
    hear(0x80, 7, -62, 38);
    // Nor does an interval of nothing, or of more than a second.
    sender_interval = 0;
    hear(0x80, 7, -63, 398);
    sender_interval = 1001;
    hear(0x80, 7, -64, 398);
    // The slot is counted in the low 32 bits.
    sender_interval = 1000;
    sender_clock = 0x100000007ull * 1024000 + 3;
    hear(0x80, 7, -65, 398);
    c5_receiver_heard(&heard);
    assert(heard.frames == 8 && heard.matches == 6 && heard.responses == 1 && !heard.dropped);
    assert(heard.weakest == -65 && heard.strongest == -60); // The range is the beacons' own.
    assert(c5_receiver_beacons(taken, 40) == 7);
    assert(taken[0].kind == c5_frame_beacon && taken[0].us == 9000000 && taken[0].rssi == -60 && taken[0].noise == -96);
    assert(taken[0].period_us == 102400 && taken[0].slot == 1234 && taken[0].late_us == 785);
    assert(taken[1].kind == c5_frame_response && taken[1].us == 9040000 && taken[1].rssi == -61);
    assert(!taken[1].period_us && !taken[1].slot && !taken[1].late_us);
    assert(taken[2].kind == c5_frame_beacon && !taken[2].period_us && !taken[2].slot && !taken[2].late_us);
    assert(taken[3].period_us == 102400 && taken[3].slot == 1235 && taken[3].late_us == 785);
    assert(!taken[4].period_us && !taken[5].period_us && taken[5].rssi == -64);
    assert(taken[6].period_us == 1024000 && taken[6].slot == 7 && taken[6].late_us == 3);
    // A queue that is full turns a response away as it does a beacon, and counts it.
    for (int i = 0; i < 33; ++i)
        hear(0x50, 7, -70, 472);
    c5_receiver_heard(&heard);
    assert(heard.responses == 33 && !heard.matches && heard.dropped == 1);
    // A place in the queue that held a beacon gives a response none of its schedule.
    assert(c5_receiver_beacons(taken, 40) == 32);
    for (int i = 0; i < 32; ++i)
        assert(taken[i].kind == c5_frame_response && !taken[i].period_us && !taken[i].slot && !taken[i].late_us);
    c5_receiver_heard(&heard);
    assert(!heard.responses && !heard.dropped); // Each call starts these counts again too.
    // With nothing watched a probe response is a frame and no more.
    c5_receiver_watch(NULL);
    hear(0x50, 7, -61, 472);
    c5_receiver_heard(&heard);
    assert(heard.frames == 1 && !heard.matches && !heard.responses);
    sender_interval = 0;
    sender_clock = 0;
    noise_floor = -97;
    // A new watch lets go of what the last one queued.
    c5_receiver_watch(target);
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
    assert(c5_receiver_tune(2412, 20, 10, 0) && manual);
    discovery_test();
    assert(!manual && !c5_receiver_capture(output, 1));
    assert(c5_receiver_tune(2412, 20, -1, 0) && c5_receiver_capture(output, 1));
    return 0;
}
