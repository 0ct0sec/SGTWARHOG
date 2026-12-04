#pragma once

#include <cstdint>

namespace warhog {
enum class BatteryLogState { Starting, NoCard, Error, Host, Recording, Waiting };
enum class BatterySave { None, Pending, Saved, Failed };
struct BatteryDetails {
    BatteryLogState log = BatteryLogState::Starting;
    BatterySave save = BatterySave::None;
    uint32_t recordingId = 0, candidateId = 0, candidateSeconds = 0, profileSeconds = 0;
    bool usingProfile = false;
};
} // namespace warhog
