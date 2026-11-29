#pragma once

#include "burst_pose.hpp"
#include "warhog/beacon_vision.hpp"

namespace warhog {
// A beacon reaches the instrument with the time the Wi-Fi task handed it over, which
// follows its end closely. It is placed between the IMU readings on either side of it, as
// a raw burst is, and waits here for the reading that comes after it. One that has waited
// 100 ms, or whose pose is lost, goes to the tracker as a level alone. Beacons leave in the
// order they came.
class BeaconFeed {
public:
    static constexpr unsigned Capacity = 16;
    // A beacon lasts up to about three milliseconds at the rates beacons are sent, so the
    // readings must cover that long before the handover.
    static constexpr uint64_t AirMs = 3, MaxWaitMs = 100;

    void clear() { count_ = 0; }
    unsigned room() const { return Capacity - count_; }
    // False when there is no room. Take from the receiver only what room() allows.
    bool push(uint64_t handedMs, int rssiDbm) {
        if (count_ == Capacity) return false;
        waiting_[count_++] = {handedMs, rssiDbm};
        return true;
    }

    // span(start, end, before, after) finds the readings around a measurement, as
    // PoseSampler::span and PoseHistory::span do. poseValid says whether the newest
    // reading is one at all.
    template <typename Span>
    void settle(uint64_t nowMs, bool poseValid, Span&& span, signal::BeaconTracker& tracker) {
        unsigned kept = 0;
        for (unsigned i = 0; i < count_; ++i) {
            const Waiting beacon = waiting_[i];
            const uint64_t start = beacon.ms > AirMs ? beacon.ms - AirMs : 0;
            signal::Pose before, after;
            // Nothing may overtake a beacon that is still waiting: the tracker takes them in order.
            if (kept) waiting_[kept++] = beacon;
            else if (span(start, beacon.ms, before, after))
                tracker.ingest(beacon.rssi, beacon.ms, burstPose(before, after, start, beacon.ms));
            else if (!poseValid || (nowMs >= beacon.ms && nowMs - beacon.ms > MaxWaitMs))
                tracker.ingest(beacon.rssi, beacon.ms, {});
            else waiting_[kept++] = beacon;
        }
        count_ = kept;
    }

private:
    struct Waiting {
        uint64_t ms;
        int rssi;
    };
    Waiting waiting_[Capacity]{};
    unsigned count_ = 0;
};
} // namespace warhog
