#pragma once

#include "warhog/signal_plot.hpp"

namespace warhog::signal {

// A network sends about ten beacons a second. It counts as heard while the newest is no
// older than this, the same second a raw burst is given.
constexpr uint64_t BeaconFreshMs = 1000;
// The rate is counted over this long, so that it stands still between one beacon and the next.
constexpr uint64_t BeaconRateMs = 2000;

struct BeaconSnapshot : DirectionPlot {
    bool watching = false;      // A network was picked and the receiver is on its channel.
    ScanObservation network{};  // Its RSSI came from discovery, before the plot started.
    bool heard = false, fresh = false;
    // The mean of the beacons of the last second, which is steadier than any one of them.
    // Once that second is empty, the level of the newest beacon.
    int levelDbm = -127;
    uint64_t ageMs = 0;         // Since the newest beacon.
    unsigned perSecond = 0;     // Beacons a second over the last two, rounded up.
};

// One network's beacons as the Spectrum image hears them around its raw bursts. Each is a
// reading of that network alone, at the pose the handset had as it arrived. So is each
// probe response it sends, and a beacon that was due and not heard is a reading of a kind.
// Caller serializes access.
class BeaconTracker {
public:
    // Start again for this network. An observation that is not valid watches nothing.
    void watch(const ScanObservation& network);
    bool watching() const { return watching_; }
    const ScanObservation* target() const { return watching_ ? &network_ : nullptr; }
    // Forget what was heard and keep the watch: after sleep, or a visit to the trace.
    void reset();
    void resetDirection() { direction_.reset(); }
    // Submit each beacon once, with the time it arrived and a pose bracketed around that
    // time. A missing pose leaves the level and the rate live. Every beacon with a pose
    // enters the field. The sector ring takes one in 120 ms, as it does of raw bursts, so
    // that its 256 readings span the 30-second sweep window.
    // A probe response (beacon false) is sent as a beacon is and is one more reading of the
    // sweep. It is no beacon: the level shown, the rate and the silence are the beacons' own.
    bool ingest(int rssiDbm, uint64_t ms, const Pose& arrivalPose, bool beacon = true);
    // A beacon was due at ms and was not heard. It bears on the bearing of a network heard
    // near the level where beacons stop decoding, and on nothing else.
    void miss(uint64_t ms, const Pose& duePose);
    // The receiver's noise floor in dBm, as the MAC gives it with a frame. A missing beacon
    // is counted NoiseToMissedDb above it: on the board the floor read -97 dBm at 2.4 GHz
    // and -91 dBm at 5 GHz. One that is no floor is not taken.
    static constexpr int NoiseToMissedDb = 2;
    void setNoiseFloor(int dbm);
    void snapshot(uint64_t nowMs, const Pose& live, BeaconSnapshot& out) const;

private:
    struct Arrival {
        uint32_t ms; // The low 32 bits of the clock.
        int8_t rssi;
    };
    static constexpr unsigned Arrivals = 32; // Three seconds of beacons. The rate reads two.
    ScanObservation network_{};
    std::array<Arrival, Arrivals> arrivals_{};
    unsigned arrivalCount_ = 0, nextArrival_ = 0;
    uint64_t lastMs_ = 0;
    bool watching_ = false;
    DirectionSweep direction_;
};

} // namespace warhog::signal
