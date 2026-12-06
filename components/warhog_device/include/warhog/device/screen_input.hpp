#pragma once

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

// A Vision plot is worked by turning the handset, so a deliberate turn or tilt is use of
// the screen. A resting gyro drifts far more slowly than this asks for and never counts.
class HandsetMotion {
public:
    // Feed every pose reading. True when the pose stands MinDeg from where it stood at most
    // WindowMs earlier, within one uninterrupted IMU reference.
    bool moved(bool valid, uint32_t epoch, float yawDeg, float inclineDeg, uint64_t ms) {
        if (!valid) {
            held_ = false;
            return false;
        }
        const bool comparable = held_ && epoch == epoch_ && ms >= ms_ && ms - ms_ <= WindowMs;
        const bool turned = comparable &&
            (std::fabs(std::remainder(yawDeg - yaw_, 360.0f)) >= MinDeg || std::fabs(inclineDeg - incline_) >= MinDeg);
        if (comparable && !turned) return false;
        held_ = true;
        epoch_ = epoch;
        yaw_ = yawDeg;
        incline_ = inclineDeg;
        ms_ = ms;
        return turned;
    }

private:
    static constexpr float MinDeg = 6;
    static constexpr uint64_t WindowMs = 2000;
    bool held_ = false;
    uint32_t epoch_ = 0;
    float yaw_ = 0, incline_ = 0;
    uint64_t ms_ = 0;
};
} // namespace warhog
