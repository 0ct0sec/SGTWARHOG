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
    int peakRssi = -127;
    float yawDeg = 0, pitchDeg = 0;
    uint32_t ageMs = 0;
};

struct Snapshot {
    bool hasTarget = false, poseFresh = false, locked = false;
    ScanObservation target{};
    uint64_t targetAgeMs = 0;
    Pose pose{};
    std::array<Sector, SectorCount> sectors{};
    unsigned sampleCount = 0, occupiedSectors = 0, coverageDeg = 0;
    int bestSector = -1;
    std::array<int8_t, TrendSize> trend{}; // Oldest to newest, ending at trendCount.
    unsigned trendCount = 0;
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
    // A single on-channel passive dwell measured this AP. The caller must
    // bracket the dwell with stable poses in one reference. An invalid pose
    // updates scalar RSSI only. ms is the observation time on that clock.
    void focus(const ScanObservation& ap, uint64_t ms, const Pose& pose);
    Snapshot snapshot(uint64_t nowMs, const Pose& live) const;
    void resetDirection();

private:
    struct Entry {
        ScanObservation ap{};
        uint64_t lastMs = 0;
    };
    struct Sample {
        uint64_t ms;
        float yaw, pitch;
        int8_t dbm;
    };
    static constexpr unsigned SampleCapacity = 96;
    std::array<Entry, MaxTargets> entries_{};
    std::array<Sample, SampleCapacity> samples_{};
    std::array<int8_t, TrendSize> trend_{};
    unsigned count_ = 0, sampleSize_ = 0, nextSample_ = 0, trendSize_ = 0, nextTrend_ = 0;
    int selected_ = -1;
    uint32_t epoch_ = 0;
    int qualifiedSector_ = -1;
    uint64_t qualifiedPeakMs_ = 0;
    uint64_t lastFocusMs_ = 0;
    bool haveFocus_ = false;
    void resetTarget();
    void pushTrend(int16_t rssi);
    bool listed(unsigned i, uint64_t nowMs) const;
    int summarizeSweep(uint64_t nowMs, Snapshot& out) const;
};

} // namespace warhog::signal
