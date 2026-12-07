#pragma once

#include "warhog/pose.hpp"
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace warhog {
// Touch keeps the display awake. Arm taps only after seeing a release on
// visible controls, so a held boot or wake contact cannot activate them.
class ScreenInput {
public:
    explicit ScreenInput(uint64_t nowMs) : lastActivityMs_(nowMs) {}

    bool idle(uint64_t nowMs, uint16_t timeoutSeconds) const {
        return timeoutSeconds && nowMs - lastActivityMs_ >= uint32_t(timeoutSeconds) * 1000;
    }

    // Returns a tap once, on release, at the original press coordinates.
    bool sample(uint64_t nowMs, bool valid, unsigned contacts, int x, int y, bool controlsVisible) {
        if (!valid) {
            if (down_ || !controlsVisible)
                cancelled_ = true;
            return false;
        }
        if (contacts) {
            lastActivityMs_ = nowMs;
            if (!down_) {
                down_ = true;
                pressedMs_ = nowMs;
                startX_ = x;
                startY_ = y;
            }
            if (contacts != 1 || !controlsVisible || std::abs(x - startX_) > 16 || std::abs(y - startY_) > 16)
                cancelled_ = true;
            return false;
        }
        const bool tapped = down_ && controlsVisible && !cancelled_ && nowMs - pressedMs_ < 1500;
        if (down_ && controlsVisible)
            lastActivityMs_ = nowMs;
        down_ = false;
        cancelled_ = !controlsVisible;
        return tapped;
    }

    // Use of the device that is not a touch, such as turning it in a Vision plot.
    void keepAwake(uint64_t nowMs) { lastActivityMs_ = nowMs; }

    int x() const { return startX_; }
    int y() const { return startY_; }
    void cancelPendingTap() {
        if (down_) cancelled_ = true;
    }

private:
    uint64_t lastActivityMs_, pressedMs_ = 0;
    int startX_ = 0, startY_ = 0;
    bool down_ = false, cancelled_ = true;
};

// Count deliberate walking, turning or tilting on an open Vision plot as screen use.
class HandsetMotion {
public:
    bool moved(const signal::Pose& pose) {
        const bool comparable = pose.valid && anchor_.valid && pose.epoch == anchor_.epoch &&
                                pose.ms >= anchor_.ms && pose.ms - anchor_.ms <= WindowMs;
        if (comparable) {
            const bool turned = std::fabs(std::remainder(pose.yawDeg - anchor_.yawDeg, 360.0f)) >= MinDeg ||
                                std::fabs(pose.pitchDeg - anchor_.pitchDeg) >= MinDeg;
            const auto& p = pose.position;
            if (anchor_.position.epoch != p.epoch) anchor_.position = p;
            const bool walked = p.usable() && p.distanceSquared(anchor_.position) >= 0.5f * 0.5f;
            if (!turned && !walked) return false;
        }
        anchor_ = pose;
        return comparable;
    }

private:
    static constexpr float MinDeg = 6;
    static constexpr uint64_t WindowMs = 2000;
    signal::Pose anchor_{};
};
} // namespace warhog
