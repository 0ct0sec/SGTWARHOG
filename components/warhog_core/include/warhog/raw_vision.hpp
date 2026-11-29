#pragma once

#include "warhog/signal_plot.hpp"
#include "warhog/spectrum.hpp"

namespace warhog::signal {

constexpr unsigned RawFftColumns = 64;
constexpr uint64_t RawFreshMs = 1000;

struct RawReading {
    int centerMHz = 0, rateMHz = 0;
    bool hasBurst = false, clipped = false, gainChanged = false;
    uint8_t gainIndex = 0;
    float acDbfs = spectrum::FloorDbfs, peakDbfs = spectrum::FloorDbfs;
    std::array<int8_t, RawFftColumns> fft{}; // Bin maxima, from center − Fs/2 through +Fs/2.
    std::array<int8_t, TrendSize> trend{};  // Oldest to newest unclipped, same-gain AC measurements.
    unsigned trendCount = 0;
};

struct RawSnapshot : DirectionPlot, RawReading {
    bool fresh = false;
    uint64_t ageMs = 0;
};

class RawTracker {
public:
    // Begin an empty segment whenever center, rate, filter or gain changes,
    // and after sleep/reentry. No input is accepted until the center/rate are set.
    void reset(int centerMHz, int rateMHz);
    void resetDirection() { direction_.reset(); }
    // Submit each completed burst once. Use its capture time, and a pose
    // bracketed around that capture. A missing pose leaves all scalar data live.
    bool ingest(const spectrum::Frame& frame, uint64_t ms, const Pose& capturePose);
    RawSnapshot snapshot(uint64_t nowMs, const Pose& live) const;
    void snapshot(uint64_t nowMs, const Pose& live, RawSnapshot& out) const;
private:
    RawReading reading_;
    uint64_t lastMs_ = 0;
    DirectionSweep direction_;
};

} // namespace warhog::signal
