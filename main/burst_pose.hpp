#pragma once
#include "warhog/signal_plot.hpp"
#include <cmath>

namespace warhog {
// A raw ADC burst is short. Its two surrounding gyro samples must share a
// reference and cover the acquisition call without a large turn or a gap.
inline signal::Pose burstPose(const signal::Pose& before, const signal::Pose& after,
                              uint64_t start, uint64_t end) {
    if (!before.valid || !after.valid || !before.epoch || before.epoch != after.epoch ||
        before.ms > start || start > end || end > after.ms || after.ms - before.ms > 100)
        return {};
    const float turn = std::remainder(after.yawDeg - before.yawDeg, 360.f);
    const float tilt = after.pitchDeg - before.pitchDeg;
    if (!std::isfinite(turn) || !std::isfinite(tilt) || std::abs(turn) > 8 || std::abs(tilt) > 8)
        return {};
    const uint64_t mid = start + (end - start) / 2;
    const float fraction = after.ms == before.ms ? 0.f : float(mid - before.ms) / float(after.ms - before.ms);
    return {true, before.epoch, before.yawDeg + turn * fraction, before.pitchDeg + tilt * fraction, mid};
}
}
