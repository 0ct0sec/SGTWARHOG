#pragma once

#include <array>
#include <cstdint>

namespace warhog::signal {

// Where a sweep says its signal comes from, and how far to trust that.
struct Bearing {
    bool valid = false;   // The measured headings or positions constrain a fit.
    bool locked = false;  // The fit is steady enough to show as a bearing.
    float deg = 0;        // Clockwise azimuth in the local yaw reference, [0, 360).
    float sigmaDeg = 180; // One-sigma spread of that heading.
    float meanDb = -127;  // Midpoint of the fitted level range.
    float swingDb = 0;    // Top of the fitted curve over its bottom.
    float inclineDeg = 0; // Handset incline for a turn, signed gradient elevation for a 3D walk.
    uint8_t bins = 0;     // Five-degree headings that hold a reading.
    uint16_t arcDeg = 0;  // Heading covered, less the widest gap.
    bool walking = false;      // Heading of increasing signal across measured receiver positions.
    bool hasElevation = false; // Independent vertical displacement constrained the walking fit.
    // Maximum fitted level over the turn, or across the places sampled on a walk.
    float peakDb() const { return meanDb + swingDb * 0.5f; }
};

// The bearing of one sweep, from every reading of it. Caller serializes access.
//
// One mean level is kept for each five degrees of heading. The level round the circle is
// fitted with its first harmonic, mean + a cos(heading) + b sin(heading), and the bearing
// is the heading at which that curve is highest. A peak hold lets the one strongest reading
// decide, and fading puts that reading almost anywhere on the side that faces the
// transmitter. The fit takes the whole shape: the fall toward the operator's own shadow
// says as much as the rise toward the transmitter.
//
// Each thirty-degree sector is then left out in turn and the bearing found again. The
// spread of those answers is what one missing or misleading sector could do to it. A
// floor is added for what no sweep can show: the lean of the unit's own pattern, and
// power that arrives by reflection from somewhere else.
//
// tools/vision_model/bearing.py is this class in Python, where its numbers were chosen
// on simulated sweeps before it was built here. tests/bearing_fit_vectors.inc holds the
// two to each other.
class BearingFit {
public:
    static constexpr unsigned BinDeg = 5, Bins = 360 / BinDeg, SectorBins = 6, Sectors = Bins / SectorBins;
    // A heading read again after VisitMs starts a new mean. A bin counts in full for
    // FullMs after it was last read, then fades, and is gone at GoneMs.
    static constexpr int32_t VisitMs = 10000, FullMs = 15000, GoneMs = 30000;
    // Readings at one heading share its fading, so a bin's weight stops growing here.
    static constexpr unsigned Saturate = 2;
    // A reading this far under its bin's mean, or a bin this many spreads under the curve,
    // counts as that far under and no further: a glitch, or a deep fade.
    static constexpr float ReadingClipDb = 8.0f, BinClipSpreads = 2.5f;
    // A beacon that was due and not heard counts as a reading at MissedDbm, or at the
    // level given to setMissedLevel(), while the mean of what was heard stands within
    // MissedWithinDb of that. A strong network loses a beacon to a collision, not to its level.
    static constexpr float MissedDbm = -95.0f, MissedWithinDb = 14.0f;
    // What no sweep can show, added to the fit's own spread. It is a floor and not the
    // lock's error: on the model's sweeps, with the pattern the first turn of the unit
    // showed, two locks in three lay within eighteen degrees in sight of the transmitter.
    static constexpr float FloorDeg = 10.0f;
    static constexpr unsigned FitBins = 6, FitArcDeg = 90;
    // A lock needs this arc, these bins, this swing and this spread. Once given it is kept
    // until the spread passes HoldSigmaDeg. The two limits leave the sectors about 14 and
    // 19 degrees of the spread over its floor.
    static constexpr unsigned LockArcDeg = 210, LockBins = 12;
    static constexpr float LockSwingDb = 2.0f, LockSigmaDeg = 17.0f, HoldSigmaDeg = 21.5f;

    void reset();
    // The level a beacon that was due and not heard is counted at: a little under the
    // level at which the receiver stops decoding them, which follows its noise floor and
    // so differs between the bands. A reset keeps it.
    void setMissedLevel(float dbm) { missedDbm_ = dbm; }
    // A reading at this heading. It is fitted at the next report, not here: on the board
    // a fit takes some four milliseconds, and one for every reading took a sixth of the
    // instrument's bursts away while the unit was turned.
    void observe(float levelDb, uint64_t ms, float yawDeg, float inclineDeg);
    // A beacon was due at this heading and was not heard.
    void miss(uint64_t ms, float yawDeg);
    // The fit as a page shows it. Only a reading gives a lock: a report that follows one
    // may give it or keep it, and time alone can take it away and never give it back. So
    // a report settles the lock as well as telling it, which is why the caller serializes.
    Bearing report(uint64_t nowMs) const;
    // The fit alone. held says a lock stands, which lets it stand a little longer.
    Bearing fit(uint64_t nowMs, bool held) const;

private:
    struct Bin {
        float total = 0;  // Sum of the levels of this visit.
        uint32_t ms = 0;  // When it was last read or missed: the low 32 bits of the clock.
        uint8_t count = 0, missed = 0;
        int8_t incline = 0;
    };
    // The normal equations of one sector: the six distinct terms of the 3x3 matrix, and the right side.
    struct Sums {
        float m[6], v[3];
    };
    std::array<Bin, Bins> bins_{};
    // A lock stands, and a reading has come since it was last judged.
    mutable bool held_ = false, fresh_ = false;
    float missedDbm_ = MissedDbm;
    // Scratch for the fit, kept off the stacks of the tasks that ask for it.
    mutable std::array<float, Bins> values_{}, weights_{};
    mutable std::array<Sums, Sectors> sectors_{};

    Bin& visit(uint64_t ms, float yawDeg);
    void sum() const;
    bool solve(int without, float beta[3]) const;
};

} // namespace warhog::signal
