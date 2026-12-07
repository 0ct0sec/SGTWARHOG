#include "c5_receiver.h"

#include "esp_event.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_private/esp_modem_clock.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "heap_memory_layout.h"
#include "nvs_flash.h"
#include "soc/soc.h"
#include <stdatomic.h>
#include <string.h>

#if !CONFIG_IDF_TARGET_ESP32C5 || !CONFIG_ESP_PHY_ENABLE_CERT_TEST
#error "C5 analyser requires the ESP32-C5 RF certification library"
#endif
#if ESP_IDF_VERSION != ESP_IDF_VERSION_VAL(5, 5, 5)
#error "Requalify the C5 analyser for this ESP-IDF version"
#endif

// Private interfaces in the C5 archives pinned by c5_receiver.cmake.
extern void adctrig(unsigned last_word, unsigned source, unsigned trigger, unsigned clock,
                    unsigned option4, unsigned option5, unsigned option6, unsigned option7,
                    unsigned option8);
extern void phy_set_chanfreq(unsigned mhz, unsigned mode);
extern void phy_stop_tx_tone(unsigned stop);
extern void phy_pbus_workmode(void);
extern void phy_pbus_xpd_tx_off(void);
extern void phy_pbus_xpd_rx_on(unsigned enable);
extern void phy_set_rxclk_en(unsigned enable);
extern void force_rx_gain(unsigned enable, unsigned index, unsigned table);
extern unsigned phy_chip_i2c_readReg(unsigned block, unsigned host, unsigned reg);
extern void phy_i2c_writeReg(unsigned block, unsigned host, unsigned reg, unsigned value);

// librftest also links a factory command parser. This image has no RF command interpreter.
int cmd_parse(char *cmd, char *name, int *argc, char **argv) {
    (void)cmd;
    (void)name;
    (void)argc;
    (void)argv;
    return -1;
}

enum {
    capture_bank_start = 0x40820000,
    capture_bank_end = 0x40840000,
    capture_buffer = 0x40830000,
    sram_owner = 0x60095004,
    gain_control = 0x600a702c,
    buffer_words = (capture_bank_end - capture_buffer) / sizeof(uint32_t),
    guard_words = 4,
};

SOC_RESERVE_MEMORY_REGION(capture_bank_start, capture_bank_end, warhog_analyser_dump);
// Absolute symbol supplied by c5_receiver.ld. The modem chooses this address.
extern volatile uint32_t warhog_c5_iq_buffer[buffer_words];

typedef struct {
    unsigned rate_mhz;
    unsigned clock;
    unsigned automatic_filter_mhz;
} sample_rate_t;

static const sample_rate_t rates[] = {
    {4, 10, 11}, {8, 8, 11}, {10, 6, 11}, {20, 4, 20}, {40, 2, 40}, {80, 0, 48},
};

typedef struct {
    unsigned width_mhz;
    unsigned wide;
    unsigned filter_code;
} analog_filter_t;

// Two-sided analogue filter targets from the C5 noise-bandwidth measurements
// in ESPARGOS/esp-sdr docs/rx-controls.md. Selecting bandwidth independently
// of sample rate permits aliasing whenever the signal exceeds ±Fs/2.
static const analog_filter_t filters[] = {
    {11, 0, 60},
    {20, 0, 12},
    {40, 1, 12},
    {48, 1, 0},
};

static const char *const tag = "c5_receiver";
static const sample_rate_t *active_rate;
static const analog_filter_t *active_filter;
static bool radio_ready;
static unsigned tuned_mhz;

static volatile c5_heard_t heard;
static uint8_t watched[6];
static volatile bool watching;

// The Wi-Fi task writes a frame and then moves the head. The analyser task reads up to
// the head and then moves the tail. Each index has one writer, and a word is written whole.
enum { beacon_slots = 32 };
static c5_beacon_t beacon_queue[beacon_slots];
static volatile uint32_t beacon_head, beacon_tail;

enum { network_slots = 16 };
static c5_network_t networks[network_slots];
static atomic_uint network_head, network_tail, discovery_channel;

// The Wi-Fi task produces, the instrument task consumes. Keep only the identity and
// level from infrastructure beacons received on their advertised primary channel.
static void discover(const wifi_promiscuous_pkt_t *packet, unsigned channel) {
    const uint8_t *frame = packet->payload;
    if (packet->rx_ctrl.rx_state || packet->rx_ctrl.channel != channel ||
        packet->rx_ctrl.sig_len < 36 + 4)
        return;
    unsigned end = packet->rx_ctrl.sig_len - 4; // FCS is not an information element.
    if (packet->rx_ctrl.dump_len < end)
        end = packet->rx_ctrl.dump_len;
    if (end < 36 || frame[0] != 0x80 || !(frame[34] & 1) ||
        memcmp(frame + 10, frame + 16, 6) != 0)
        return;
    const uint8_t *ssid = NULL;
    unsigned ssid_length = 0;
    for (unsigned i = 36; i < end;) {
        if (end - i < 2)
            return;
        const unsigned id = frame[i++], length = frame[i++];
        if (length > end - i)
            return;
        if (id == 0) {
            if (ssid || length > 32)
                return;
            ssid = frame + i;
            ssid_length = length;
        }
        // A strong AP can bleed into an adjacent channel. Both DS Parameter Set
        // and HT Operation identify the AP's primary channel in their first byte.
        if ((id == 3 || id == 61) && (!length || frame[i] != channel))
            return;
        i += length;
    }
    if (!ssid)
        return;
    const unsigned head = atomic_load_explicit(&network_head, memory_order_relaxed);
    if (head - atomic_load_explicit(&network_tail, memory_order_acquire) >= network_slots)
        return;
    c5_network_t *ap = &networks[head % network_slots];
    memcpy(ap->bssid, frame + 16, sizeof(ap->bssid));
    memset(ap->ssid, 0, sizeof(ap->ssid));
    memcpy(ap->ssid, ssid, ssid_length);
    ap->channel = (uint8_t)channel;
    ap->rssi = packet->rx_ctrl.rssi;
    atomic_store_explicit(&network_head, head + 1, memory_order_release);
}

// Runs in the Wi-Fi task for every frame the MAC decodes while this receiver holds the
// PHY. A frame's transmitter is its second address, ten bytes in. A beacon starts 0x80
// and a probe response 0x50. Both carry the sender's clock 24 bytes in and the beacon
// interval after it, in units of 1,024 microseconds.
static void frame_heard(void *buffer, wifi_promiscuous_pkt_type_t type) {
    const wifi_promiscuous_pkt_t *packet = buffer;
    ++heard.frames;
    if (type != WIFI_PKT_MGMT || packet->rx_ctrl.sig_len < 16)
        return;
    const unsigned channel = atomic_load_explicit(&discovery_channel, memory_order_acquire);
    if (channel) {
        discover(packet, channel);
        return;
    }
    const uint8_t *frame = packet->payload;
    const bool wanted = watching;
    const bool beacon = frame[0] == 0x80;
    // A response is taken only from the watched address. The count without a watch is of beacons.
    if (!(beacon || (wanted && frame[0] == 0x50)) || (wanted && memcmp(frame + 10, watched, sizeof(watched)) != 0))
        return;
    const int8_t rssi = (int8_t)packet->rx_ctrl.rssi;
    if (beacon) {
        if (!heard.matches || rssi < heard.weakest)
            heard.weakest = rssi;
        if (!heard.matches || rssi > heard.strongest)
            heard.strongest = rssi;
        ++heard.matches;
    } else {
        ++heard.responses;
    }
    if (!wanted)
        return;
    const uint32_t head = beacon_head;
    if (head - beacon_tail >= beacon_slots) {
        ++heard.dropped;
        return;
    }
    c5_beacon_t *queued = &beacon_queue[head % beacon_slots];
    queued->us = esp_timer_get_time();
    queued->rssi = rssi;
    queued->noise = (int8_t)packet->rx_ctrl.noise_floor;
    queued->kind = beacon ? c5_frame_beacon : c5_frame_response;
    queued->period_us = queued->slot = queued->late_us = 0;
    // The length counts the four bytes of check sequence after the body.
    if (beacon && packet->rx_ctrl.sig_len >= 24 + 10 + 4) {
        uint64_t clock;
        uint16_t interval;
        memcpy(&clock, frame + 24, sizeof(clock));
        memcpy(&interval, frame + 32, sizeof(interval));
        if (interval && interval <= 1000) {
            queued->period_us = interval * 1024u;
            queued->slot = (uint32_t)(clock / queued->period_us);
            queued->late_us = (uint32_t)(clock % queued->period_us);
        }
    }
    beacon_head = head + 1;
}

void c5_receiver_watch(const uint8_t address[6]) {
    watching = false;
    if (address) {
        memcpy(watched, address, sizeof(watched));
        watching = true;
    }
    // A beacon queued for the last address while this ran is let go with the rest.
    beacon_tail = beacon_head;
    c5_heard_t discard;
    c5_receiver_heard(&discard);
}

void c5_receiver_heard(c5_heard_t *out) {
    if (out) {
        out->frames = heard.frames;
        out->matches = heard.matches;
        out->responses = heard.responses;
        out->dropped = heard.dropped;
        out->weakest = heard.weakest;
        out->strongest = heard.strongest;
    }
    heard.frames = heard.matches = heard.responses = heard.dropped = 0;
}

unsigned c5_receiver_beacons(c5_beacon_t *out, unsigned capacity) {
    const uint32_t head = beacon_head;
    uint32_t tail = beacon_tail;
    unsigned taken = 0;
    while (out && taken < capacity && tail != head)
        out[taken++] = beacon_queue[tail++ % beacon_slots];
    beacon_tail = tail;
    return taken;
}

static bool succeeded(esp_err_t err, const char *operation) {
    if (err == ESP_OK)
        return true;
    ESP_LOGE(tag, "%s: %s", operation, esp_err_to_name(err));
    return false;
}

unsigned c5_receiver_discovery_channels(const char *country_code, uint8_t channels[c5_max_channels]) {
    wifi_country_t country;
    if (!radio_ready || !country_code || !channels)
        return 0;
    // Release a gain held by the previous plot before the driver touches the PHY.
    force_rx_gain(0, 0, 0);
    active_filter = NULL;
    active_rate = NULL;
    if (!succeeded(esp_wifi_set_country_code(country_code, false), "discovery country") ||
        !succeeded(esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO), "discovery bands") ||
        !succeeded(esp_wifi_get_country(&country), "discovery channels"))
        return 0;
    unsigned count = 0;
    for (unsigned ch = country.schan; ch <= 14 && ch < (unsigned)country.schan + country.nchan; ++ch)
        if (ch) channels[count++] = (uint8_t)ch;
    static const uint8_t five[] = {36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120,
                                   124, 128, 132, 136, 140, 144, 149, 153, 157, 161, 165, 169, 173, 177};
    for (unsigned i = 0; i < sizeof(five); ++i)
        if (!country.wifi_5g_channel_mask || (country.wifi_5g_channel_mask & (1u << (i + 1))))
            channels[count++] = five[i];
    return count;
}

c5_listen_result_t c5_receiver_listen(uint8_t channel) {
    atomic_store_explicit(&discovery_channel, 0, memory_order_release);
    const esp_err_t result = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (result != ESP_OK)
        return result == ESP_ERR_INVALID_ARG ? c5_channel_rejected : c5_listen_failed;
    atomic_store_explicit(&discovery_channel, channel, memory_order_release);
    return c5_listening;
}

bool c5_receiver_next_network(c5_network_t *out) {
    const unsigned tail = atomic_load_explicit(&network_tail, memory_order_relaxed);
    if (!out || tail == atomic_load_explicit(&network_head, memory_order_acquire))
        return false;
    *out = networks[tail % network_slots];
    atomic_store_explicit(&network_tail, tail + 1, memory_order_release);
    return true;
}

void c5_receiver_end_discovery(void) {
    atomic_store_explicit(&discovery_channel, 0, memory_order_release);
    const unsigned head = atomic_load_explicit(&network_head, memory_order_acquire);
    atomic_store_explicit(&network_tail, head, memory_order_release);
    // Raw acquisition normally takes the PHY from a MAC parked on channel 1.
    // Restore that baseband state, even when the last dwell was on the other band.
    if (radio_ready)
        succeeded(esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE), "restore receiver channel");
}

bool c5_receiver_init(void) {
    if (radio_ready)
        return true;
    if (!succeeded(nvs_flash_init(), "NVS"))
        return false;
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE && !succeeded(err, "event loop"))
        return false;

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (!succeeded(esp_wifi_init(&config), "Wi-Fi initialization"))
        return false;
    if (!succeeded(esp_wifi_set_storage(WIFI_STORAGE_RAM), "RAM storage") ||
        !succeeded(esp_wifi_set_mode(WIFI_MODE_NULL), "null radio mode") ||
        !succeeded(esp_wifi_start(), "radio startup") ||
        !succeeded(esp_wifi_set_ps(WIFI_PS_NONE), "receive clock") ||
        !succeeded(esp_wifi_set_promiscuous_rx_cb(frame_heard), "frame counter") ||
        !succeeded(esp_wifi_set_promiscuous(true), "receive enable") ||
        !succeeded(esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE), "initial channel")) {
        esp_wifi_stop();
        esp_wifi_deinit();
        return false;
    }
    // The vendor snapshot routine reads the Bluetooth modem register block
    // even for Wi-Fi raw samples. Leave its bus clock enabled for this session.
    modem_clock_module_enable(PERIPH_BT_MODULE);
    esp_log_level_set("phy", ESP_LOG_WARN);
    radio_ready = true;
    return true;
}

bool c5_receiver_frequency_valid(unsigned mhz) {
    return (mhz >= 2400 && mhz <= 2483) || (mhz >= 5150 && mhz <= 5895);
}

unsigned c5_receiver_gain_max(void) {
    if (!radio_ready)
        return 0;
    unsigned index = (REG_READ(gain_control) >> 8) & 127u;
    return index < 90u ? index : 0;
}

bool c5_receiver_tune(unsigned mhz, unsigned rate_mhz, int gain, unsigned filter_mhz) {
    if (!radio_ready || !c5_receiver_frequency_valid(mhz) || gain < -1 || gain >= 90) {
        return false;
    }
    const sample_rate_t *rate = NULL;
    for (unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i) {
        if (rates[i].rate_mhz == rate_mhz)
            rate = &rates[i];
    }
    if (!rate)
        return false;

    if (filter_mhz == 0)
        filter_mhz = rate->automatic_filter_mhz;
    const analog_filter_t *filter = NULL;
    for (unsigned i = 0; i < sizeof(filters) / sizeof(filters[0]); ++i) {
        if (filters[i].width_mhz == filter_mhz)
            filter = &filters[i];
    }
    if (!filter)
        return false;

    if (!active_filter || active_filter->wide != filter->wide || tuned_mhz != mhz) {
        // Release any manual gain before the PHY installs this frequency's table.
        force_rx_gain(0, 0, 0);
        phy_set_chanfreq(mhz, filter->wide);
        phy_stop_tx_tone(1);
        phy_pbus_workmode();
        phy_pbus_xpd_tx_off();
        phy_pbus_xpd_rx_on(1);
        phy_set_rxclk_en(1);
    }
    force_rx_gain(0, 0, 0);
    if (gain >= 0) {
        unsigned maximum = c5_receiver_gain_max();
        if ((unsigned)gain > maximum)
            gain = (int)maximum;
        esp_rom_delay_us(2);
        force_rx_gain(1, (unsigned)gain, 0);
    }
    esp_rom_delay_us(2);
    tuned_mhz = mhz;
    active_filter = filter;
    active_rate = rate;
    return true;
}

bool c5_receiver_capture(uint32_t *out, unsigned count) {
    if (!active_rate || out == NULL || !count || count > buffer_words - guard_words)
        return false;
    volatile uint32_t *const buffer = warhog_c5_iq_buffer;
    // Bits 28..31 of the hardware words are unused, so the sentinel cannot
    // coincide with a valid sample. Guard words sit beyond the requested burst.
    const uint32_t unwritten = 0xf8e91c37u;
    const uint32_t guard = 0xbe4571a0u;
    for (unsigned i = 0; i < count; ++i)
        buffer[i] = unwritten;
    for (unsigned i = 0; i < guard_words; ++i)
        buffer[count + i] = guard + i;

    unsigned saved_filter[2];
    for (unsigned i = 0; i < 2; ++i) {
        saved_filter[i] = phy_chip_i2c_readReg(0x67, 1, 6 + i);
        unsigned value = (saved_filter[i] & ~63u) | active_filter->filter_code;
        phy_i2c_writeReg(0x67, 1, 6 + i, value);
    }
    uint32_t owner = REG_READ(sram_owner);
    // The stock routine bounds its completion poll and returns no status.
    // Software-triggered raw RX, with every factory RF stimulus option zero.
    adctrig(count - 1, 0, 0, active_rate->clock, 0, 0, 0, 0, 0);
    REG_WRITE(sram_owner, owner);
    for (unsigned i = 0; i < 2; ++i)
        phy_i2c_writeReg(0x67, 1, 6 + i, saved_filter[i]);
    for (unsigned i = 0; i < guard_words; ++i) {
        if (buffer[count + i] != guard + i) {
            active_filter = NULL;
            active_rate = NULL;
            ESP_LOGE(tag, "RF capture exceeded requested buffer");
            return false;
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        if (buffer[i] == unwritten)
            return false;
    }
    for (unsigned i = 0; i < count; ++i) {
        uint32_t raw = buffer[i];
        // Q+jI = j*conj(I+jQ): undo the RF inversion without losing either rail.
        out[i] = (raw & 0x0ff00000u) | ((raw & 1023u) << 10) | ((raw >> 10) & 1023u);
    }
    return true;
}
