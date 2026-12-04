#pragma once

#include <cstdint>

namespace warhog::ui::sarge {
// The most recent new identity committed to the journal. Ordinary repeat receptions leave it alone.
struct Discovery {
    uint32_t ordinal = 0;
    uint8_t channel = 0;
    int8_t rssi = 0;
    bool hidden = false, positioned = false;
};
} // namespace warhog::ui::sarge
