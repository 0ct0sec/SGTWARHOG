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
    uint32_t matches;          // Of those, the ones the watched address sent.
    int8_t weakest, strongest; // RSSI of the matches in dBm. Unset while there are none.
} c5_heard_t;
// Count the frames one transmitter sends, or every beacon when address is NULL.
void c5_receiver_watch(const uint8_t address[6]);
void c5_receiver_heard(c5_heard_t *out);

#ifdef __cplusplus
}
#endif
