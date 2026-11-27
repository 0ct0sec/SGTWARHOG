#include "warhog/battery_profile.hpp"

#include <algorithm>

namespace warhog {
namespace {

// Denser knots cover the flatter portion of a typical 4.2 V LiPo discharge.
constexpr uint16_t upperKnots[] = {
    4030, 3980, 3930, 3880, 3830, 3790, 3760, 3730, 3700, 3640
};
constexpr unsigned upperCount = sizeof(upperKnots) / sizeof(upperKnots[0]);
constexpr int kneeStartMv = upperKnots[upperCount - 1], kneeStepMv = 20;
constexpr uint16_t minMv = 2500, maxMv = 4350;
constexpr int halfBandMv = 5; // Approximately half a CH32 ADC count referred to BAT.
constexpr int weightScale = 2 * halfBandMv;

uint16_t bandVoltage(unsigned band)
{
    if (band < upperCount) return upperKnots[band];
    return static_cast<uint16_t>(kneeStartMv - (band - upperCount + 1) * kneeStepMv);
}

// Select two evenly spaced measured bands between 3.64 V and the
// observed cutoff. The lower knee varies with both the pack and its load.
constexpr unsigned profileBand(unsigned knot, uint16_t endMv)
{
    if (knot < upperCount) return knot;
    constexpr unsigned segments = BatteryProfile::KnotCount - upperCount + 1;
    const unsigned segment = knot - upperCount + 1;
    const unsigned gridSteps = ((kneeStartMv - endMv) * segment + segments * kneeStepMv / 2) /
                               (segments * kneeStepMv);
    return upperCount - 1 + gridSteps;
}

int weightAbove(int mv, int threshold)
{
    return std::clamp(mv - threshold + halfBandMv, 0, weightScale);
}

uint16_t median(uint16_t a, uint16_t b, uint16_t c)
{
    return std::clamp(c, std::min(a, b), std::max(a, b));
}

} // namespace

bool BatteryProfile::valid() const
{
    if (fullMv < MinFullMv || fullMv > maxMv || endMv < minMv || endMv > MaxEndMv ||
        durationSeconds < MinDurationSeconds || durationSeconds > MaxDurationSeconds)
        return false;
    uint32_t previous = 0;
    for (uint32_t crossing : crossingSeconds) {
        if (crossing <= previous || crossing >= durationSeconds || crossing - previous < 10)
            return false;
        previous = crossing;
    }
    return durationSeconds - previous >= 10;
}

int16_t BatteryProfile::remainingMinutes(uint16_t mv) const
{
    if (!valid() || mv > fullMv || mv < endMv) return -1;
    if (mv == endMv) return 0;
    uint16_t highMv = fullMv;
    uint32_t highTime = 0;
    for (unsigned i = 0; i <= KnotCount; ++i) {
        const uint16_t lowMv = i < KnotCount ? bandVoltage(profileBand(i, endMv)) : endMv;
        const uint32_t lowTime = i < KnotCount ? crossingSeconds[i] : durationSeconds;
        if (mv >= lowMv) {
            const uint32_t elapsed = highTime +
                (lowTime - highTime) * (highMv - mv) / (highMv - lowMv);
            // Show at least one minute above the measured endpoint.
            return static_cast<int16_t>(std::max<uint32_t>(1, (durationSeconds - elapsed + 30) / 60));
        }
        highMv = lowMv;
        highTime = lowTime;
    }
    return -1;
}

bool BatteryProfileBuilder::add(uint32_t elapsedSeconds, uint16_t mv)
{
    if (rejected_) return false;
    if (mv < minMv || mv > maxMv ||
        (samples_ && (elapsedSeconds <= lastSec_ || elapsedSeconds - lastSec_ > MaxGapSeconds ||
                      elapsedSeconds - firstSec_ > BatteryProfile::MaxDurationSeconds))) {
        rejected_ = true;
        return false;
    }
    if (!samples_) {
        firstSec_ = elapsedSeconds;
    } else {
        const uint32_t delta = elapsedSeconds - lastSec_;
        // Integrate time above each knot. A short sag contributes only the
        // seconds it actually lasted, even if it crosses multiple knots. A
        // plateau on the knot contributes half its dwell time. This measures
        // the middle of that ambiguous plateau instead of its first crossing.
        constexpr unsigned bands = sizeof(aboveTime_) / sizeof(aboveTime_[0]);
        static_assert(profileBand(BatteryProfile::KnotCount - 1, minMv) < bands);
        for (unsigned i = 0; i < bands; ++i) {
            const uint16_t threshold = bandVoltage(i);
            aboveTime_[i] += delta * (weightAbove(lastMv_, threshold) + weightAbove(mv, threshold));
        }
        windowSeconds_ += delta;
        windowMvSeconds_ += delta * (lastMv_ + mv);
        // The highest sample bounds the voltage sustained for this whole window.
        // A short sag spanning two windows cannot lower either one's baseline.
        windowPeakMv_ = std::max({windowPeakMv_, lastMv_, mv});
        if (windowSeconds_ >= 60) {
            const uint16_t mean = static_cast<uint16_t>(windowMvSeconds_ / (2 * windowSeconds_));
            if (!lowestSustainedMv_ || windowPeakMv_ < lowestSustainedMv_) lowestSustainedMv_ = windowPeakMv_;
            if (mean >= lowestSustainedMv_ + 30) ++raisedMinutes_;
            else raisedMinutes_ = 0;
            windowSeconds_ = windowMvSeconds_ = 0;
            windowPeakMv_ = 0;
            if (raisedMinutes_ >= 2) {
                rejected_ = true;
                return false;
            }
        }
    }
    thirdMv_ = prevMv_;
    prevMv_ = lastMv_;
    lastMv_ = mv;
    lastSec_ = elapsedSeconds;
    if (++samples_ == 3) {
        fullMv_ = median(thirdMv_, prevMv_, lastMv_);
        if (fullMv_ < BatteryProfile::MinFullMv) rejected_ = true;
    }
    return !rejected_;
}

bool BatteryProfileBuilder::finish(BatteryProfile &out) const
{
    if (rejected_ || samples_ < 3) return false;
    BatteryProfile profile;
    profile.fullMv = fullMv_;
    profile.endMv = median(thirdMv_, prevMv_, lastMv_);
    profile.durationSeconds = lastSec_ - firstSec_;
    // Isolated valid points or repeated large gaps cannot establish coverage.
    if (profile.endMv > BatteryProfile::MaxEndMv || profile.durationSeconds > (samples_ - 1) * 20 ||
        lastMv_ > profile.endMv + 30 || (lowestSustainedMv_ && profile.endMv > lowestSustainedMv_ + 15))
        return false;
    for (unsigned i = 0; i < BatteryProfile::KnotCount; ++i)
        profile.crossingSeconds[i] = (aboveTime_[profileBand(i, profile.endMv)] + weightScale) /
                                     (2 * weightScale);
    if (!profile.valid()) return false;
    out = profile;
    return true;
}

} // namespace warhog
