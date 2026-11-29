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
// The gyro's resting offset, measured flat and still once in a power session, rides with
// every restart from one image into the other. Keep it just before restarting and take
// it once at boot. Only a software restart delivers it.
void keepGyroBias(const float degreesPerSecond[3]);
bool takeGyroBias(float degreesPerSecond[3]);
}
