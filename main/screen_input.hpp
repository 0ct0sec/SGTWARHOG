#pragma once

#include <cstdint>
#include <cstdlib>

namespace warhog {
// Touch is the only activity that keeps the display awake. A contact that
// began in the dark stays consumed until a successful release sample.
class ScreenInput {
public:
    ScreenInput(uint64_t nowMs, uint16_t timeoutSeconds)
        : lastActivityMs_(nowMs), timeoutMs_(uint32_t(timeoutSeconds) * 1000) {}

    bool idle(uint64_t nowMs) const {
        return timeoutMs_ && nowMs - lastActivityMs_ >= timeoutMs_;
    }

    // Returns a tap once, on release, at the original press coordinates.
    bool sample(uint64_t nowMs, bool valid, bool pressed, int x, int y, bool lit) {
        if (!valid) {
            cancelled_ = true;
            return false;
        }
        if (pressed) {
            lastActivityMs_ = nowMs;
            if (!down_) {
                down_ = true;
                cancelled_ = !lit;
                pressedMs_ = nowMs;
                startX_ = x;
                startY_ = y;
            } else if (!lit || std::abs(x - startX_) > 16 || std::abs(y - startY_) > 16) {
                cancelled_ = true;
            }
            return false;
        }
        if (!down_)
            return false;
        down_ = false;
        if (lit)
            lastActivityMs_ = nowMs;
        return lit && !cancelled_ && nowMs - pressedMs_ < 1500;
    }

    int x() const { return startX_; }
    int y() const { return startY_; }

private:
    uint64_t lastActivityMs_, pressedMs_ = 0;
    uint32_t timeoutMs_;
    int startX_ = 0, startY_ = 0;
    bool down_ = false, cancelled_ = false;
};
} // namespace warhog
