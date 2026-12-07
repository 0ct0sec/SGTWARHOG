#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The analyser task owns this receiver from initialization until reboot.
bool c5_receiver_init(void);
bool c5_receiver_frequency_valid(unsigned mhz);
// Rates in MS/s: 4, 8, 10, 20, 40, 80. Gain -1 selects hardware AGC.
// Filter targets in MHz: 11, 20, 40, 48 or 0 for a rate-matched preset.
bool c5_receiver_tune(unsigned mhz, unsigned rate_mhz, int gain, unsigned filter_mhz);
unsigned c5_receiver_gain_max(void);
// Captures 1..16380 complex samples. The packed result has signed 10-bit I
// and Q at bit 0 and bit 10, with the hardware gain index at bit 20.
// The raw ADC fields are exchanged, giving j*conj(raw) and retaining every
// endpoint. Higher RF is a positive FFT frequency, with a fixed +90° rotation
// relative to simple conjugation.
bool c5_receiver_capture(uint32_t *out, unsigned count);

// What the Wi-Fi MAC went on decoding around the captures, counted since the last call.
// The counts are kept by the Wi-Fi task and read here without a lock: good to a frame.
typedef struct {
    uint32_t frames;           // Frames delivered whole.
    uint32_t matches;          // Of those, the watched address's beacons, or every beacon with no watch.
    uint32_t responses;        // The watched address's probe responses.
    uint32_t dropped;          // Beacons and responses that found the queue full.
    int8_t weakest, strongest; // RSSI of the matches in dBm. Unset while there are none.
} c5_heard_t;
// Count and queue the beacons and probe responses one access point sends, or count every
// beacon when address is NULL. Either starts the count and the queue afresh.
void c5_receiver_watch(const uint8_t address[6]);
void c5_receiver_heard(c5_heard_t *out);

enum { c5_frame_beacon = 0, c5_frame_response = 1 };
// One frame from the watched address whose level compares from one heading to the next:
// the level the MAC reported for it, and the time on the esp_timer clock at which the
// Wi-Fi task handed it over, within a few milliseconds of its end. A beacon is sent whole,
// at one power, to nobody in particular. A probe response is an answer to one station,
// sent as a beacon is: on the board the two came at the same rate and within 0.1 dB of
// each other, and a busy access point sent half as many responses again as beacons. A data
// frame may be beamformed at a client or sent at another power, and is not taken.
typedef struct {
    int64_t us;
    // A beacon's place on the access point's own schedule, from the clock and the interval
    // it carries: the interval in microseconds, the number of its slot (low 32 bits) and
    // how far into the slot it was stamped. With these a beacon that was due and not
    // heard can be counted. All zero for a response, and for a beacon too short to carry
    // them or with an interval of nothing or of more than a second.
    uint32_t period_us, slot, late_us;
    int8_t rssi;  // dBm.
    int8_t noise; // The receiver's noise floor as the MAC gave it with this frame, dBm.
    uint8_t kind; // c5_frame_beacon or c5_frame_response.
} c5_beacon_t;
// Take up to capacity of the queued frames, oldest first. The queue holds 32, two to three
// seconds of what one network sends, and turns the newest away while it is full.
unsigned c5_receiver_beacons(c5_beacon_t *out, unsigned capacity);

// Passive discovery shares the radio with raw acquisition. The analyser task stops
// capturing, gets the configured country's channels, and spends a dwell on each.
enum { c5_max_channels = 42 };
unsigned c5_receiver_discovery_channels(const char *country_code, uint8_t channels[c5_max_channels]);
typedef enum { c5_listening, c5_channel_rejected, c5_listen_failed } c5_listen_result_t;
c5_listen_result_t c5_receiver_listen(uint8_t channel);
typedef struct {
    uint8_t bssid[6];
    char ssid[33];
    uint8_t channel;
    int8_t rssi;
} c5_network_t;
bool c5_receiver_next_network(c5_network_t *out);
// Discard queued discoveries. A fresh raw tune is required after channel hopping.
void c5_receiver_end_discovery(void);

#ifdef __cplusplus
}
#endif
