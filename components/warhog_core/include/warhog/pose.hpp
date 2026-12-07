#pragma once

#include <cmath>
#include <cstdint>

namespace warhog::signal {

// Metres from a local inertial origin. Forward is yaw zero, right is yaw 90°.
// The position reference can expire while the gyro still provides a heading.
struct WalkPosition {
    uint32_t epoch = 0;
    float forwardM = 0, rightM = 0, upM = 0;
    float distanceSquared(const WalkPosition& other) const {
        const float f = forwardM - other.forwardM, r = rightM - other.rightM, u = upM - other.upM;
        return f * f + r * r + u * u;
    }
    bool usable() const {
        return epoch && std::isfinite(forwardM) && std::isfinite(rightM) && std::isfinite(upM);
    }
};

// Clockwise-positive yaw about gravity, relative to one uninterrupted IMU
// reference. WARHOG reports handset incline (flat to upright) in pitchDeg.
struct Pose {
    bool valid = false;
    uint32_t epoch = 0;
    float yawDeg = 0, pitchDeg = 0;
    uint64_t ms = 0;
    WalkPosition position{};
};

} // namespace warhog::signal
