#pragma once

#include "warhog/core.hpp"

namespace warhog::signal {

using Bssid = std::array<uint8_t, 6>;
constexpr unsigned MaxTargets = 12, SectorCount = 12, TrendSize = 32;
constexpr uint64_t SignalFreshMs = 5000, PoseFreshMs = 150, SweepWindowMs = 30000;

// Clockwise-positive yaw about gravity, relative to one uninterrupted IMU
// reference. WARHOG reports handset incline (flat to upright) in pitchDeg.
struct Pose {
    bool valid = false;
    uint32_t epoch = 0;
    float yawDeg = 0, pitchDeg = 0;
    uint64_t ms = 0;
};

struct Sector {
    unsigned count = 0;
    int peakDb = -127; // dBm for beacon RSSI, dBFS for raw receiver power.
    float yawDeg = 0, pitchDeg = 0;
    uint32_t ageMs = 0;
    // Most recent pose-tagged reading, independent of the strongest reading above.
    int latestDb = -127;
    float latestYawDeg = 0;
    uint32_t latestAgeMs = UINT32_MAX;
};

struct SweepStats {
    std::array<Sector, SectorCount> sectors{};
    unsigned sampleCount = 0, occupiedSectors = 0, coverageDeg = 0;
};

// Peak observation within one measured 15° yaw × 15° incline cell. Age is
// the age of that peak. The source snapshot supplies the units and RF identity.
struct FieldCell {
    int16_t yawDegX10 = 0, inclineDegX10 = 0;
    int8_t peakDb = -127;
    uint8_t count = 0;
    uint16_t ageMs = 0;
};
constexpr unsigned MaxFieldCells = 96;
static_assert(sizeof(FieldCell) == 8);

struct DirectionPlot : SweepStats {
    bool poseFresh = false, locked = false;
    Pose pose{};
    int bestSector = -1;
    std::array<FieldCell, MaxFieldCells> cells{};
    unsigned cellCount = 0;
};

struct Snapshot : DirectionPlot {
    bool hasTarget = false;
    ScanObservation target{};
    uint64_t targetAgeMs = 0;
    std::array<int8_t, TrendSize> trend{}; // Oldest to newest, ending at trendCount.
    unsigned trendCount = 0;
};

// All samples in one sweep must measure the same quantity at the same
// receiver settings. Pose and RF time use the same monotonic clock.
class DirectionSweep {
public:
    void reset();
    void observe(int8_t levelDb, uint64_t ms, const Pose& pose, uint32_t minSpacingMs = 0);
    void project(uint64_t nowMs, const Pose& live, DirectionPlot& out) const;
private:
    struct Sample {
        uint64_t ms;
        float yaw, pitch;
        int8_t levelDb;
    };
    static constexpr unsigned SampleCapacity = MaxFieldCells;
    std::array<Sample, SampleCapacity> samples_{};
    unsigned sampleSize_ = 0, nextSample_ = 0;
    uint32_t epoch_ = 0;
    int qualifiedSector_ = -1;
    uint64_t qualifiedPeakMs_ = 0;
    int summarizeSweep(uint64_t nowMs, SweepStats& out) const;
    void projectField(uint64_t nowMs, DirectionPlot& out) const;
};

struct TargetList {
    std::array<ScanObservation, MaxTargets> rows{};
    std::array<uint64_t, MaxTargets> agesMs{};
    unsigned count = 0;
};

// Caller serializes access. The discovery catalog and current target's
// evidence live in RAM. Survey scan completion provides scalar RSSI only.
class Tracker {
public:
    void observe(const ScanObservation& ap, uint64_t ms);
    const ScanObservation* selected() const;
    TargetList targets(uint64_t nowMs) const;
    bool select(const Bssid& bssid, uint64_t nowMs);
    // A tapped row may have left the live catalog while the press was held.
    bool selectDisplayed(const ScanObservation& shown, uint64_t originalMs, uint64_t nowMs);
    // A single on-channel passive dwell measured this AP. The caller must
    // bracket the dwell with stable poses in one reference. An invalid pose
    // updates scalar RSSI only. ms is the observation time on that clock.
    void focus(const ScanObservation& ap, uint64_t ms, const Pose& pose);
    Snapshot snapshot(uint64_t nowMs, const Pose& live) const;
    void snapshot(uint64_t nowMs, const Pose& live, Snapshot& out) const;
    void resetDirection() { direction_.reset(); }

private:
    struct Entry {
        ScanObservation ap{};
        uint64_t lastMs = 0;
    };
    std::array<Entry, MaxTargets> entries_{};
    DirectionSweep direction_;
    std::array<int8_t, TrendSize> trend_{};
    unsigned count_ = 0, trendSize_ = 0, nextTrend_ = 0;
    int selected_ = -1;
    uint64_t lastFocusMs_ = 0;
    bool haveFocus_ = false;
    void resetTarget();
    void pushTrend(int16_t rssi);
    bool listed(unsigned i, uint64_t nowMs) const;
    unsigned replacementSlot(bool keepSelected) const;
};

} // namespace warhog::signal
