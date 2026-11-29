#include "warhog/raw_vision.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::signal {

void RawTracker::reset(int centerMHz, int rateMHz, unsigned gainRun) {
    reading_ = {};
    reading_.centerMHz = centerMHz;
    reading_.rateMHz = rateMHz;
    lastMs_ = 0;
    haveFieldGain_ = false;
    gainRun_ = std::max(1u, gainRun); // The first clean burst sets the field's gain and ends any run.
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
    if (!haveFieldGain_) {
        fieldGain_ = frame.gainIndex;
        haveFieldGain_ = true;
    } else if (frame.gainIndex != fieldGain_) {
        if (!oddRun_ || frame.gainIndex != oddGain_) {
            oddGain_ = frame.gainIndex;
            oddRun_ = 0;
        }
        if (++oddRun_ < gainRun_) {
            ++reading_.gainOddBursts;
            return true;
        }
        // Levels taken at two gains cannot share a history or a field.
        fieldGain_ = frame.gainIndex;
        reading_.trendCount = 0;
        direction_.reset();
        ++reading_.gainRestarts;
    }
    oddRun_ = 0;
    const auto level = static_cast<int8_t>(std::lround(frame.acDbfs));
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
