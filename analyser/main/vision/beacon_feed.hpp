#pragma once

#include "warhog/device/burst_pose.hpp"
#include "warhog/beacon_vision.hpp"

namespace warhog {
// A beacon reaches the instrument with the time the Wi-Fi task handed it over, which
// follows its end closely. It is placed between the IMU readings on either side of it, as
// a raw burst is, and waits here for the reading that comes after it. One that has waited
// 100 ms, or whose pose is lost, goes to the tracker as a level alone. Beacons leave in the
// order they came. A probe response is placed the same way, and so is a beacon that was
// due and not heard, at the time it was due. One of those that cannot be placed has no
// level to give and is let go.
class BeaconFeed {
public:
    static constexpr unsigned Capacity = 16;
    // A beacon lasts up to about three milliseconds at the rates beacons are sent, so the
    // readings must cover that long before the handover.
    static constexpr uint64_t AirMs = 3, MaxWaitMs = 100;
    enum class Kind : uint8_t { Beacon, Response, Missed };
    // Told of everything that leaves, with the pose it was given, for the console's trace.
    using Trace = void (*)(Kind, uint64_t ms, int rssiDbm, const signal::Pose&);
    Trace trace = nullptr;

    void clear() { count_ = 0; }
    unsigned room() const { return Capacity - count_; }
    // False when there is no room. Take from the receiver only what room() allows.
    bool push(uint64_t handedMs, int rssiDbm, Kind kind = Kind::Beacon) {
        if (count_ == Capacity) return false;
        waiting_[count_++] = {handedMs, rssiDbm, kind};
        return true;
    }
    // A beacon that was due at dueMs and was not heard.
    bool pushMissed(uint64_t dueMs) { return push(dueMs, 0, Kind::Missed); }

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
                deliver(beacon, burstPose(before, after, start, beacon.ms), tracker);
            else if (!poseValid || (nowMs >= beacon.ms && nowMs - beacon.ms > MaxWaitMs))
                deliver(beacon, {}, tracker);
            else waiting_[kept++] = beacon;
        }
        count_ = kept;
    }

private:
    struct Waiting {
        uint64_t ms;
        int rssi;
        Kind kind;
    };
    void deliver(const Waiting& frame, const signal::Pose& pose, signal::BeaconTracker& tracker) {
        if (frame.kind == Kind::Missed) tracker.miss(frame.ms, pose);
        else tracker.ingest(frame.rssi, frame.ms, pose, frame.kind == Kind::Beacon);
        if (trace) trace(frame.kind, frame.ms, frame.rssi, pose);
    }
    Waiting waiting_[Capacity]{};
    unsigned count_ = 0;
};
} // namespace warhog
