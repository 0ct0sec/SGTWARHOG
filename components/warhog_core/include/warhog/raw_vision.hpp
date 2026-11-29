#pragma once

#include "warhog/signal_plot.hpp"
#include "warhog/spectrum.hpp"

namespace warhog::signal {

constexpr unsigned RawFftColumns = 64;
constexpr uint64_t RawFreshMs = 1000;
// The top stage of the receiver's gain table. On this board the resting level fell one dB
// for each index below the table's top, at six centers on both bands: within a dB of that
// line over these eighteen at 5 GHz and a dB and a half at 2.4 GHz. Further down the
// receiver's own output noise takes over, a quiet burst no longer reads lower as the gain
// falls, and the steps cannot be told from it.
constexpr unsigned RawGainStageSpan = 18;

struct RawReading {
    int centerMHz = 0, rateMHz = 0;
    bool hasBurst = false, clipped = false, gainChanged = false;
    uint8_t gainIndex = 0;
    float acDbfs = spectrum::FloorDbfs, peakDbfs = spectrum::FloorDbfs;
    std::array<int8_t, RawFftColumns> fft{}; // Bin maxima, from center − Fs/2 through +Fs/2.
    std::array<int8_t, TrendSize> trend{};  // Oldest to newest unclipped AC levels, stated at one gain.
    unsigned trendCount = 0;
    // Bursts set aside because their gain was not the field's, and the times the field
    // started again at a new gain. Both since the last reset, for the console.
    unsigned gainOddBursts = 0, gainRestarts = 0;
    // Bursts that entered the field from two or more indices below the table's top, where
    // AGC had turned the gain down for a frame. Since the last reset, for the console.
    unsigned gainReferred = 0;
};

struct RawSnapshot : DirectionPlot, RawReading {
    bool fresh = false;
    uint64_t ageMs = 0;
};

class RawTracker {
public:
    // Begin an empty segment whenever center, rate, filter or gain changes,
    // and after sleep/reentry. No input is accepted until the center/rate are set.
    // gainRun is how many clean bursts running at one new gain make that gain the
    // field's: two where the receiver's gain is held, and more where hardware AGC moves
    // it with every frame that arrives.
    // gainTop is the top index of the receiver's gain table at this tuning, given where
    // hardware AGC moves the gain, and zero where the gain is held. With it, a burst taken
    // within RawGainStageSpan indices of the top enters the field whatever its index, at
    // its level plus one dB for each index below the top: the level it would have read
    // there. Its reading keeps the level and the index it was measured at.
    void reset(int centerMHz, int rateMHz, unsigned gainRun = 2, unsigned gainTop = 0);
    void resetDirection() { direction_.reset(); }
    // The field holds one gain. A burst that mixes gains, or a lone burst at another gain,
    // is shown as a reading and set aside: the receiver's gain can twitch for one burst
    // while a frame arrives. Two clean bursts in a row at a new gain are a real change,
    // and the field starts again from the second. Under AGC that run is longer, and the
    // whole top stage of the table counts as one gain: see reset().
    // Submit each completed burst once. Use its capture time, and a pose
    // bracketed around that capture. A missing pose leaves all scalar data live.
    bool ingest(const spectrum::Frame& frame, uint64_t ms, const Pose& capturePose);
    RawSnapshot snapshot(uint64_t nowMs, const Pose& live) const;
    void snapshot(uint64_t nowMs, const Pose& live, RawSnapshot& out) const;
private:
    RawReading reading_;
    uint64_t lastMs_ = 0;
    uint8_t fieldGain_ = 0, oddGain_ = 0, gainTop_ = 0;
    bool haveFieldGain_ = false;
    unsigned gainRun_ = 2, oddRun_ = 0; // Bursts running at oddGain_, up to gainRun_.
    DirectionSweep direction_;
};

} // namespace warhog::signal
