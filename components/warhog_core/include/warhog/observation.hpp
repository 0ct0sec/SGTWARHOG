#pragma once

#include "warhog/navigation.hpp"

#include <array>

namespace warhog {

enum class Auth : uint8_t { Open, Wep, Wpa, Wpa2, WpaWpa2, Enterprise, Wpa3, Wpa2Wpa3, Unknown };

// Why a durable observation was saved without adding an identity to the ledger.
// Untracked means the ledger was full, so the identity's history is unknown.
enum class ObservationUpdate : uint8_t { None, FirstMapped, FirstFused, ReceiverMoved, RadioChanged, Untracked };

struct ScanObservation {
    std::array<uint8_t, 6> bssid{};
    std::array<char, 33> ssid{};
    uint16_t channel = 0;
    int16_t rssi = -127;
    Auth auth = Auth::Unknown;
    bool valid() const;
};

struct Record {
    ScanObservation radio{};
    Position position{};
    uint64_t capturedMs = 0;
    int64_t utc = 0;
    TimeSource timeSource = TimeSource::None;
    uint16_t frequencyMhz = 0;
    bool exportable() const;
};

uint16_t channelFrequency(uint16_t channel);
const char* authText(Auth auth);

} // namespace warhog
