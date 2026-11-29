#pragma once

#include "analyser_boot.hpp"
#include "warhog/core.hpp"

namespace warhog::iqhandoff {
// Main application task at boot; radio owner at the explicit mode switch.
bool available(BootApp destination);
// Returns true after selecting the boot partition. The caller closes its
// active session and restarts. This record describes the last heard AP.
bool selectBoot(BootApp destination, const ScanObservation& target);
// Consume exactly once at the start of either image, before board/radio init.
bool take(BootApp running, ScanObservation& target);
}
