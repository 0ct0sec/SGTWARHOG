#pragma once

#include "warhog/bearing_fit.hpp"
#include "warhog/observation.hpp"

namespace warhog::signal {

using Bssid = std::array<uint8_t, 6>;
// The catalog holds this many networks. A room can hold more than twelve, and with twelve
// a row left the list within a second or two of being listed.
constexpr unsigned MaxTargets = 48, SectorCount = 12, TrendSize = 32;
// A reading is tied to a pose taken within PoseFreshMs of it. A plot stays on screen
// against a pose up to PoseHeldMs old, which covers every gap the IMU itself bridges.
constexpr uint64_t SignalFreshMs = 5000, PoseFreshMs = 150, PoseHeldMs = 1000, SweepWindowMs = 30000;
// The field remembers what each direction measured for two minutes. A direction measured
// again after ten seconds takes the new level, stronger or not.
constexpr uint64_t FieldWindowMs = 120000, FieldRefreshMs = 10000;
constexpr unsigned FieldCellDeg = 5, FieldYawBins = 360 / FieldCellDeg, FieldInclineBins = 180 / FieldCellDeg;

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

// Peak observation within one measured 5° yaw × 5° incline cell, at the pose it was taken.
// Age is the age of that peak in tenths of a second. The count stops at 255 readings.
// The source snapshot supplies the units and RF identity.
struct FieldCell {
    int16_t yawDegX10 = 0, inclineDegX10 = 0;
    int8_t peakDb = -127;
    uint8_t count = 0;
    uint16_t ageDs = 0;
};
// Every direction a pose can face has a cell, so a patient sweep can fill a whole plot.
constexpr unsigned MaxFieldCells = FieldYawBins * FieldInclineBins;
static_assert(sizeof(FieldCell) == 8);

struct DirectionPlot : SweepStats {
    bool poseFresh = false;
    // The sweep has a bearing: the fit of every reading is steady enough to show. It is
    // bearing.locked, kept beside the pose for the pages that read it.
    bool locked = false;
    Pose pose{};
    // The fit of the sweep's readings, locked or not, as of the snapshot.
    Bearing bearing{};
    // Since the reading that last bore on the fit. A lock that no reading has renewed is old.
    uint32_t bearingAgeMs = 0;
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
// The sweep is about 40 KB and a plot three times that. Firmware keeps both off its
// task stacks and out of internal RAM, and fills a plot in place.
class DirectionSweep {
public:
    void reset();
    // Every reading enters the field and the fit that gives the bearing. The sector
    // statistics take readings at least minSpacingMs apart, so their 30-second ring spans
    // the whole window.
    void observe(int8_t levelDb, uint64_t ms, const Pose& pose, uint32_t minSpacingMs = 0);
    // A beacon was due at ms and was not heard. It bears on the fit as a reading at the
    // level where beacons stop decoding, for a network heard near that level, and enters
    // nothing else. A pose that would not place a reading places no miss either.
    void miss(uint64_t ms, const Pose& pose);
    // The level such a beacon is counted at. See BearingFit::setMissedLevel().
    void setMissedLevel(float dbm) { fit_.setMissedLevel(dbm); }
    void project(uint64_t nowMs, const Pose& live, DirectionPlot& out) const;
private:
    struct Sample {
        uint64_t ms;
        float yaw, pitch;
        int8_t levelDb;
    };
    // One direction's standing reading. The time is the low 32 bits of the clock.
    struct Patch {
        uint32_t ms;
        int16_t yawDegX10, inclineDegX10;
        int8_t peakDb;
        uint8_t count;
    };
    static constexpr unsigned SampleCapacity = 256;
    std::array<Sample, SampleCapacity> samples_{};
    std::array<Patch, MaxFieldCells> field_{};
    mutable std::array<float, SampleCapacity> headings_{}; // Scratch for the arc. The caller serializes access.
    unsigned sampleSize_ = 0, nextSample_ = 0;
    uint32_t epoch_ = 0;
    uint64_t lastFieldMs_ = 0;
    bool fieldUsed_ = false;
    BearingFit fit_;
    bool usesEpoch(const Pose& pose);
    void summarizeSweep(uint64_t nowMs, SweepStats& out) const;
    void notePatch(int8_t levelDb, uint64_t ms, float yaw, float pitch);
    void projectField(uint64_t nowMs, DirectionPlot& out) const;
};

struct TargetList {
    std::array<ScanObservation, MaxTargets> rows{};
    std::array<uint64_t, MaxTargets> agesMs{};
    unsigned count = 0;
};

enum class TargetPick { Selected, Expired, Unavailable };

// Caller serializes access. The discovery catalog and current target's
// evidence live in RAM. Survey scan completion provides scalar RSSI only.
class Tracker {
public:
    // A network not yet in a full catalog takes the place of one that has gone unheard
    // past the catalog's age. With none of those it takes the place of the weakest, if it
    // is 8 dB stronger or more. Otherwise it is not kept. The selected network keeps its place.
    // Hearing a network selects nothing: the list marks only a network that was picked.
    void observe(const ScanObservation& ap, uint64_t ms);
    const ScanObservation* selected() const;
    TargetList targets(uint64_t nowMs) const;
    // As firmware holds the list: off the stack and filled in place.
    void targets(uint64_t nowMs, TargetList& out) const;
    bool select(const Bssid& bssid, uint64_t nowMs);
    // A tapped row may have left the live catalog while the press was held.
    bool selectDisplayed(const ScanObservation& shown, uint64_t originalMs, uint64_t nowMs);
    // Test the newest channel before changing the current selection.
    TargetPick selectDisplayed(const ScanObservation& shown, uint64_t originalMs, uint64_t nowMs,
                               bool (*supportsCenter)(int mhz));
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
    unsigned listedIndex(const Bssid& bssid, uint64_t nowMs) const;
    void selectEntry(unsigned i);
    unsigned replacementSlot(bool keepSelected, uint64_t nowMs, bool& stale) const;
};

} // namespace warhog::signal
