#pragma once

#include "warhog/device/boot_image.hpp"
#include "warhog/observation.hpp"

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
// The instrument image asks the survey image to open on its target list. The request
// rides one software restart, as the gyro offset does. Keep it just before restarting and
// take it once at boot in either image.
void keepListRequest();
bool takeListRequest();
}
