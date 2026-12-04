#pragma once
#include "warhog/navigation.hpp"

namespace warhog::ui {
struct Model;
}
namespace warhog::recon::navigation {
bool initialize();
// All three values are captured under one lock at the beginning of a channel dwell.
struct Capture {
    Position position;
    TrustedClock clock;
    uint64_t ms;
};
Capture capture();
void populate(ui::Model &snapshot);
bool clockReady();
void receiveNetworkTime(int64_t utc, uint64_t receivedMs);
} // namespace warhog::recon::navigation
