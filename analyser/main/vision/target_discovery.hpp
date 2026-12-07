#pragma once

#include "c5_receiver.h"
#include "warhog/signal_plot.hpp"

namespace warhog::analyser {

// Lives with the instrument in PSRAM. Only the instrument task accesses the catalog.
class TargetDiscovery {
public:
    signal::Tracker catalog;
    // Called while the list is visible. Advance at most one channel per UI frame.
    bool poll(uint64_t nowMs, const char* country);
    void stop();

private:
    uint8_t channels_[c5_max_channels]{};
    unsigned count_ = 0, index_ = 0;
    uint64_t nextMs_ = 0;
    bool active_ = false, listening_ = false;
};

} // namespace warhog::analyser
