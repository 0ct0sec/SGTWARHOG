#pragma once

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
    bool sample(uint64_t nowMs, bool valid, bool pressed, int x, int y, bool controlsVisible) {
        if (!valid) {
            if (down_ || !controlsVisible)
                cancelled_ = true;
            return false;
        }
        if (pressed) {
            lastActivityMs_ = nowMs;
            if (!down_) {
                down_ = true;
                pressedMs_ = nowMs;
                startX_ = x;
                startY_ = y;
            }
            if (!controlsVisible || std::abs(x - startX_) > 16 || std::abs(y - startY_) > 16)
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
} // namespace warhog
