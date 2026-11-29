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

// The last half second of IMU readings within one reference, each sensor conversion once.
// A measurement can then be placed between the readings on either side of it, however
// much later its owner comes back to ask.
class PoseHistory {
public:
    void push(const signal::Pose& reading) {
        const signal::Pose* newest = size_ ? &readings_[(next_ + Capacity - 1) % Capacity] : nullptr;
        if (!reading.valid || (newest && reading.epoch != newest->epoch)) size_ = 0;
        if (!reading.valid || (size_ && reading.ms <= newest->ms)) return;
        readings_[next_] = reading;
        next_ = (next_ + 1) % Capacity;
        if (size_ < Capacity) ++size_;
    }

    // The last reading at or before start and the first at or after end. False until that
    // later reading exists, and once the history no longer reaches back to the start.
    bool span(uint64_t start, uint64_t end, signal::Pose& before, signal::Pose& after) const {
        bool haveBefore = false, haveAfter = false;
        for (unsigned i = 0; i < size_ && !haveAfter; ++i) {
            const auto& reading = readings_[(next_ + Capacity - size_ + i) % Capacity];
            if (reading.ms <= start) {
                before = reading;
                haveBefore = true;
            }
            if (reading.ms >= end) {
                after = reading;
                haveAfter = true;
            }
        }
        return haveBefore && haveAfter;
    }

private:
    static constexpr unsigned Capacity = 32;
    signal::Pose readings_[Capacity]{};
    unsigned size_ = 0, next_ = 0;
};
}
