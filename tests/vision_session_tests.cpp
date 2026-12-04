#include "recon/vision_session.hpp"
#include "warhog/device/burst_pose.hpp"
#include "vision/beacon_feed.hpp"
#include <cassert>

using namespace warhog;

int main() {
    const signal::Pose before{true, 7, 358, 30, 100};
    signal::Pose after{true, 7, 2, 36, 140};
    auto bracket = burstPose(before, after, 118, 122);
    assert(bracket.valid && bracket.ms == 120 && bracket.yawDeg == 360 && bracket.pitchDeg == 33);
    assert(!burstPose(before, after, 99, 121).valid);
    assert(!burstPose(before, after, 120, 141).valid);
    after.epoch = 8;
    assert(!burstPose(before, after, 120, 121).valid);
    after.epoch = 7;
    after.yawDeg = 18;
    assert(!burstPose(before, after, 120, 121).valid);

    // A burst is placed between the readings on either side of it, asked for afterwards.
    PoseHistory history;
    signal::Pose first, second;
    assert(!history.span(0, 0, first, second));
    for (uint64_t ms = 1000; ms <= 1160; ms += 16) history.push({true, 7, float(ms - 1000) / 4, 30, ms});
    assert(!history.span(1150, 1161, first, second)); // The reading after it has not come yet.
    history.push({true, 7, 40, 30, 1160});            // The same conversion, read twice.
    history.push({true, 7, 44, 30, 1176});
    assert(history.span(1150, 1161, first, second) && first.ms == 1144 && second.ms == 1176);
    bracket = burstPose(first, second, 1150, 1161);
    assert(bracket.valid && bracket.ms == 1155 && std::abs(bracket.yawDeg - 38.75f) < 0.01f);
    assert(history.span(1016, 1016, first, second) && first.ms == 1016 && second.ms == 1016);
    assert(!history.span(999, 1010, first, second));  // Began before the history does.
    for (uint64_t ms = 1192; ms <= 1192 + 31 * 16; ms += 16) history.push({true, 7, 0, 30, ms});
    assert(!history.span(1150, 1161, first, second)); // Half a second on, it has gone.
    assert(history.span(1200, 1300, first, second) && first.ms == 1192 && second.ms == 1304);
    history.push({true, 8, 0, 30, 1700});             // A new reference keeps nothing of the old.
    assert(!history.span(1250, 1300, first, second) && history.span(1700, 1700, first, second));
    history.push({false, 8, 0, 30, 1716});            // So does a lost pose, whatever it carries.
    assert(!history.span(1700, 1700, first, second));

    // A beacon is placed as a burst is, from the time the Wi-Fi task handed it over. It
    // waits for the reading that follows it.
    {
        static signal::BeaconTracker tracker;
        static signal::BeaconSnapshot heard;
        PoseHistory poses;
        const auto around = [&](uint64_t start, uint64_t end, signal::Pose& a, signal::Pose& b) {
            return poses.span(start, end, a, b);
        };
        const auto read = [&](uint64_t ms) { tracker.snapshot(ms, {true, 3, 10, 30, ms}, heard); };
        ScanObservation network;
        network.bssid = {2, 1, 2, 3, 4, 9};
        network.channel = 44;
        network.rssi = -70;
        tracker.watch(network);
        BeaconFeed feed;
        for (uint64_t ms = 2000; ms <= 2032; ms += 16) poses.push({true, 3, 10, 30, ms});
        assert(feed.room() == 16 && feed.push(2040, -61) && feed.room() == 15);
        feed.settle(2041, true, around, tracker);
        read(2041);
        assert(!heard.heard && feed.room() == 15);
        poses.push({true, 3, 12, 30, 2048});
        feed.settle(2050, true, around, tracker);
        read(2050);
        // Three milliseconds of air before the handover: between the readings at 2032 and 2048.
        assert(heard.heard && heard.levelDbm == -61 && heard.sampleCount == 1 && feed.room() == 16);
        assert(heard.cellCount == 1 && heard.cells[0].yawDegX10 == 108);
        // One that has waited 100 ms for a reading goes in as a level alone.
        assert(feed.push(2060, -58));
        feed.settle(2160, true, around, tracker);
        read(2160);
        assert(heard.ageMs == 120 && feed.room() == 15);
        feed.settle(2161, true, around, tracker);
        read(2161);
        assert(heard.ageMs == 101 && heard.sampleCount == 1 && heard.cellCount == 1 && feed.room() == 16);
        // With the pose lost there is nothing to wait for.
        assert(feed.push(2200, -55));
        feed.settle(2201, false, around, tracker);
        read(2201);
        assert(heard.ageMs == 1 && heard.levelDbm == -58 && heard.cellCount == 1); // The mean of the three.
        // Beacons leave in the order they came. One that could be placed does not overtake
        // one still waiting, here for a reading from before the pose came back.
        poses.push({false, 3, 0, 30, 2250});
        for (uint64_t ms = 2300; ms <= 2332; ms += 16) poses.push({true, 3, 40, 30, ms});
        assert(feed.push(2290, -66) && feed.push(2310, -44));
        feed.settle(2340, true, around, tracker);
        read(2340);
        assert(heard.ageMs == 140 && feed.room() == 14);
        feed.settle(2391, true, around, tracker);
        read(2391);
        assert(heard.ageMs == 81 && feed.room() == 16 && heard.cellCount == 2);
        assert(heard.cells[1].yawDegX10 == 400 && heard.cells[1].peakDb == -44);
        // A probe response is placed as a beacon is and reads the sweep alone: the level
        // shown and the silence are the beacons' own. Everything that leaves is told to
        // the trace with the pose it was given.
        static BeaconFeed::Kind tracedKind;
        static uint64_t tracedMs;
        static int tracedLevel, traced;
        static signal::Pose tracedPose;
        feed.trace = [](BeaconFeed::Kind kind, uint64_t ms, int rssi, const signal::Pose& pose) {
            tracedKind = kind;
            tracedMs = ms;
            tracedLevel = rssi;
            tracedPose = pose;
            ++traced;
        };
        for (uint64_t ms = 2400; ms <= 2448; ms += 16) poses.push({true, 3, 80, 30, ms});
        assert(feed.push(2420, -50, BeaconFeed::Kind::Response));
        feed.settle(2440, true, around, tracker);
        read(2440);
        assert(feed.room() == 16 && heard.cellCount == 3 && heard.cells[2].yawDegX10 == 800 && heard.cells[2].peakDb == -50);
        assert(heard.ageMs == 130 && heard.levelDbm == -57 && heard.perSecond == 3); // Five beacons, and no sixth.
        assert(traced == 1 && tracedKind == BeaconFeed::Kind::Response && tracedMs == 2420 && tracedLevel == -50);
        assert(tracedPose.valid && tracedPose.yawDeg == 80);
        // A beacon that was due and not heard is placed where it was due. It is no reading
        // of the field, the sectors or the level.
        assert(feed.pushMissed(2430) && feed.room() == 15);
        feed.settle(2441, true, around, tracker);
        read(2441);
        assert(feed.room() == 16 && heard.cellCount == 3 && heard.sampleCount == 2 && heard.ageMs == 131);
        assert(traced == 2 && tracedKind == BeaconFeed::Kind::Missed && tracedMs == 2430 && tracedPose.valid);
        // One that cannot be placed waits its 100 ms like any other and is then let go,
        // and what came after it waits behind it.
        assert(feed.pushMissed(2500) && feed.push(2440, -47));
        feed.settle(2600, true, around, tracker);
        assert(feed.room() == 14 && traced == 2);
        feed.settle(2601, true, around, tracker);
        read(2601);
        assert(feed.room() == 16 && traced == 4 && tracedKind == BeaconFeed::Kind::Beacon && tracedMs == 2440);
        assert(heard.cellCount == 3 && heard.cells[2].peakDb == -47 && heard.ageMs == 161);
        // Nor does one that can be placed overtake a frame that is still waiting.
        assert(feed.push(2640, -47) && feed.pushMissed(2440));
        feed.settle(2650, true, around, tracker);
        assert(feed.room() == 14 && traced == 4);
        feed.settle(2741, true, around, tracker);
        assert(feed.room() == 16 && traced == 6 && tracedKind == BeaconFeed::Kind::Missed && tracedMs == 2440 && tracedPose.valid);
        feed.trace = nullptr;
        // It holds 16 and says when it is full. A page that closes drops what is waiting.
        for (unsigned i = 0; i < 16; ++i) assert(feed.push(2500 + i, -60));
        assert(!feed.room() && !feed.push(2600, -60));
        feed.clear();
        feed.settle(2700, false, around, tracker);
        read(2700);
        assert(feed.room() == 16 && heard.ageMs == 60);
    }

    VisionSession session;
    ScanObservation ap;
    ap.bssid = {2, 1, 2, 3, 4, 5};
    ap.channel = 36;
    ap.rssi = -60;
    session.tracker.observe(ap, 100);
    VisionSession::Focus focus;
    assert(!session.begin(110, focus));
    session.setPlotting(true);
    assert(!session.begin(110, focus)); // Heard but not picked: there is nothing to listen for.
    assert(session.tracker.select(ap.bssid, 100));
    auto sample = [&](uint64_t ms, float yaw = 0) {
        session.sample({true, 1, yaw, 45, ms});
    };
    auto snapshot = [&](uint64_t ms) { return session.tracker.snapshot(ms, session.pose); };

    sample(120, 359);
    assert(session.begin(130, focus));
    assert(focus.target.bssid == ap.bssid);
    sample(160, 0);
    sample(200, 1);
    session.end(focus, 260, &ap);
    assert(snapshot(260).sampleCount == 0); // A reading 60 ms before the end does not bracket it.
    sample(275, 1);
    assert(snapshot(275).sampleCount == 1 && snapshot(275).trendCount == 2);
    // One taken within 40 ms of the end does, and the next listen can begin at once.
    assert(session.begin(280, focus));
    sample(300, 1);
    sample(340, 2);
    sample(380, 2);
    session.end(focus, 420, &ap);
    assert(snapshot(420).sampleCount == 2 && snapshot(420).trendCount == 3);
    assert(session.begin(421, focus));
    sample(440, 2);
    sample(480, 3);
    sample(520, 3);
    session.end(focus, 561, &ap);
    assert(snapshot(561).sampleCount == 2); // 41 ms: wait for the next reading.
    sample(521, 3);                         // It arrives after the end, converted 40 ms before it.
    assert(snapshot(561).sampleCount == 3 && snapshot(561).trendCount == 4);
    assert(session.begin(562, focus));
    sample(570, 3);
    session.end(focus, 611, &ap);
    assert(session.begin(612, focus));      // A listen begun meanwhile gives up that direction.
    session.end(focus, 613, nullptr);
    assert(snapshot(613).sampleCount == 3 && snapshot(613).trendCount == 5);

    sample(615, 2);
    assert(session.begin(620, focus));
    sample(640, 25);
    sample(680, 1); // A turn and return between the endpoints invalidates direction.
    sample(720);
    session.end(focus, 750, &ap);
    sample(760);
    assert(snapshot(760).sampleCount == 3 && snapshot(760).trendCount == 6);

    assert(session.begin(770, focus));
    sample(760); // Cached IMU read. The subsequent 140 ms sensor gap is real.
    sample(900);
    session.end(focus, 900, &ap);
    assert(snapshot(900).sampleCount == 3 && snapshot(900).trendCount == 7);

    assert(session.begin(920, focus));
    session.setPlotting(false); // A result from before returning to the picker is obsolete.
    assert(session.pose.valid); // The IMU reference outlives the visit.
    session.setPlotting(true);
    session.end(focus, 1040, &ap);
    sample(1060);
    assert(snapshot(1060).sampleCount == 0 && snapshot(1060).trendCount == 7);

    assert(session.begin(1070, focus));
    sample(1110);
    sample(1150);
    sample(1190);
    session.end(focus, 1200, nullptr); // No receipt must never extend RSSI freshness.
    sample(1220);
    assert(snapshot(1220).trendCount == 7);
    assert(session.begin(1240, focus));
    sample(1270);
    session.sample({});
    session.end(focus, 1380, &ap);
    assert(snapshot(1380).sampleCount == 0 && snapshot(1380).trendCount == 8);
    // A new IMU reference drops what the old one placed.
    session.sample({true, 1, 0, 45, 1400});
    assert(session.begin(1410, focus));
    sample(1440);
    sample(1480);
    session.end(focus, 1500, &ap);
    assert(snapshot(1500).sampleCount == 1);
    session.sample({true, 2, 0, 45, 1520});
    assert(session.tracker.snapshot(1520, session.pose).sampleCount == 0);
}
