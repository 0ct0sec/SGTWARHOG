#pragma once

#include <cstdint>

namespace warhog {

// Elapsed times measured on one operator-confirmed full-to-cutoff battery run.
struct BatteryProfile {
    static constexpr unsigned KnotCount = 12;
    static constexpr uint16_t MinFullMv = 4050, MaxEndMv = 3550;
    static constexpr uint32_t MinDurationSeconds = 600, MaxDurationSeconds = 48 * 3600;
    uint16_t fullMv = 0, endMv = 0;
    uint32_t durationSeconds = 0;
    uint32_t crossingSeconds[KnotCount]{};

    bool valid() const;
    // Returns -1 outside the measured range. The caller qualifies the power
    // source, freshness and load/mode before using a discharge profile.
    int16_t remainingMinutes(uint16_t mv) const;
};

class BatteryProfileBuilder {
  public:
    static constexpr uint32_t MaxGapSeconds = 45;
    // Supply fresh filtered BAT readings only, nominally every ten seconds.
    // The first timestamp is the origin. An invalid input rejects the run.
    bool add(uint32_t elapsedSeconds, uint16_t filteredMv);
    // Caller confirms the unit was unplugged, started full and reached its
    // operating cutoff. Failure leaves the destination untouched.
    bool finish(BatteryProfile &out) const;

  private:
    bool rejected_ = false;
    uint32_t samples_ = 0, firstSec_ = 0, lastSec_ = 0;
    uint16_t fullMv_ = 0, lastMv_ = 0, prevMv_ = 0, thirdMv_ = 0;
    // Ten upper knots, plus a 20 mV grid to resolve the unknown cutoff knee.
    uint32_t aboveTime_[48]{};
    uint32_t windowSeconds_ = 0, windowMvSeconds_ = 0;
    uint16_t windowPeakMv_ = 0, lowestSustainedMv_ = 0;
    unsigned raisedMinutes_ = 0;
};

} // namespace warhog
