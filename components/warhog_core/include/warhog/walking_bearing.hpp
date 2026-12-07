#pragma once

#include "warhog/bearing_fit.hpp"

namespace warhog::signal {

// Local gradient of received level along a walk. All positions are metres in
// the same yaw reference: forward is 0 degrees, right is 90, up is positive.
// Reset on a change of position reference, target, channel or receiver gain.
class WalkingBearingFit {
public:
    void reset();
    void observe(float levelDb, uint64_t ms, float forwardM, float rightM, float upM,
                 float yawDeg, float inclineDeg);
    Bearing report(uint64_t nowMs, float forwardM, float rightM, float upM) const;
    // Time of the newest position that contributed to the last report.
    uint64_t lastReadingMs() const { return supportMs_; }

private:
    struct Place {
        std::array<float, 3> pos{};
        float db = 0;
        uint64_t ms = 0;
        uint16_t attitude = 0, spanMs = 0;
        unsigned readings = 0;
    };
    static constexpr unsigned Capacity = 48;
    std::array<Place, Capacity> places_{};
    unsigned size_ = 0;
    uint64_t newestMs_ = 0;
    mutable uint64_t supportMs_ = 0, reportedThroughMs_ = 0;
    mutable bool held_ = false;
    Bearing fit(uint64_t nowMs, const std::array<float, 3>& live, uint64_t& support) const;
};

} // namespace warhog::signal
