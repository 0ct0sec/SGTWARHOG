#include "warhog/raw_vision.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {

void RawTracker::reset(int centerMHz, int rateMHz, unsigned gainRun, unsigned gainTop) {
    reading_ = {};
    reading_.centerMHz = centerMHz;
    reading_.rateMHz = rateMHz;
    lastMs_ = 0;
    haveFieldGain_ = false;
    gainRun_ = std::max(1u, gainRun); // The first clean burst sets the field's gain and ends any run.
    gainTop_ = static_cast<uint8_t>(std::min(gainTop, 255u));
    direction_.reset();
}

bool RawTracker::ingest(const spectrum::Frame& frame, uint64_t ms, const Pose& capturePose) {
    // +3.01 dBFS is possible when both independent ADC components approach
    // their limits. Zero-filled Frame{} is an unprocessed buffer (binHz=0).
    if (reading_.centerMHz <= 0 || reading_.rateMHz <= 0 || !(frame.binHz > 0) ||
        !std::isfinite(frame.acDbfs) || !std::isfinite(frame.peakDbfs) ||
        frame.acDbfs < spectrum::FloorDbfs || frame.acDbfs > 3.02f ||
        (reading_.hasBurst && ms <= lastMs_)) return false;

    reading_.hasBurst = true;
    reading_.acDbfs = frame.acDbfs;
    reading_.peakDbfs = frame.peakDbfs;
    reading_.clipped = frame.clipped;
    reading_.gainChanged = frame.gainChanged;
    reading_.gainIndex = frame.gainIndex;
    lastMs_ = ms;
    static_assert(spectrum::Columns % RawFftColumns == 0);
    constexpr unsigned width = spectrum::Columns / RawFftColumns;
    for (unsigned i = 0; i < RawFftColumns; ++i) {
        const auto* first = frame.dbfs + i * width;
        reading_.fft[i] = *std::max_element(first, first + width);
    }
    if (frame.gainChanged) ++reading_.gainOddBursts;
    if (frame.gainChanged || frame.clipped) return true;
    // Across the top stage of the table a level is stated at the top index, so every index
    // of that stage is one gain to the field. Anywhere else a level stands at its own index.
    // With no top given, the top is index zero and the stage reaches no other index.
    const unsigned below = gainTop_ >= frame.gainIndex ? gainTop_ - frame.gainIndex : UINT32_MAX;
    const bool topStage = below <= RawGainStageSpan;
    const uint8_t gain = topStage ? gainTop_ : frame.gainIndex;
    if (!haveFieldGain_) {
        fieldGain_ = gain;
        haveFieldGain_ = true;
    } else if (gain != fieldGain_) {
        if (!oddRun_ || gain != oddGain_) {
            oddGain_ = gain;
            oddRun_ = 0;
        }
        if (++oddRun_ < gainRun_) {
            ++reading_.gainOddBursts;
            return true;
        }
        // Levels taken at two gains cannot share a history or a field.
        fieldGain_ = gain;
        reading_.trendCount = 0;
        direction_.reset();
        ++reading_.gainRestarts;
    }
    oddRun_ = 0;
    if (topStage && below >= 2) ++reading_.gainReferred;
    const auto level = static_cast<int8_t>(std::lround(frame.acDbfs + (topStage ? float(below) : 0.0f)));
    if (reading_.trendCount == TrendSize) {
        std::move(reading_.trend.begin() + 1, reading_.trend.end(), reading_.trend.begin());
        --reading_.trendCount;
    }
    reading_.trend[reading_.trendCount++] = level;
    // A burst stream may run at 25 Hz. Every burst with a pose enters the field. The sector
    // ring takes one in 120 ms, so its 256 readings span the 30-second sweep window.
    // Digital silence appears in history but cannot establish an angular lobe.
    if (frame.acDbfs > spectrum::FloorDbfs)
        direction_.observe(level, ms, capturePose, 120);
    return true;
}

RawSnapshot RawTracker::snapshot(uint64_t nowMs, const Pose& live) const {
    RawSnapshot out;
    snapshot(nowMs, live, out);
    return out;
}

void RawTracker::snapshot(uint64_t nowMs, const Pose& live, RawSnapshot& out) const {
    static_cast<RawReading&>(out) = reading_;
    direction_.project(nowMs, live, out);
    out.fresh = false;
    out.ageMs = 0;
    if (reading_.hasBurst && nowMs >= lastMs_) {
        out.ageMs = nowMs - lastMs_;
        out.fresh = out.ageMs <= RawFreshMs;
    }
}

} // namespace warhog::signal
