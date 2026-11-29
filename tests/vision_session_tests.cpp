#include "../main/vision_session.hpp"
#include "../main/burst_pose.hpp"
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

    VisionSession session;
    ScanObservation ap;
    ap.bssid = {2, 1, 2, 3, 4, 5};
    ap.channel = 36;
    ap.rssi = -60;
    session.tracker.observe(ap, 100);
    VisionSession::Focus focus;
    assert(!session.begin(110, focus));
    session.setPlotting(true);
    auto sample = [&](uint64_t ms, float yaw = 0) {
        session.sample({true, 1, yaw, 45, ms});
    };
    auto snapshot = [&](uint64_t ms) { return session.tracker.snapshot(ms, session.pose); };

    sample(120, 359);
    assert(session.begin(130, focus));
    assert(focus.target.bssid == ap.bssid);
    sample(160, 0);
    sample(200, 1);
    sample(240, 2);
    session.end(focus, 260, &ap);
    assert(snapshot(260).sampleCount == 0); // The pose must bracket the end.
    sample(275, 1);
    assert(snapshot(275).sampleCount == 1 && snapshot(275).trendCount == 2);

    assert(session.begin(300, focus));
    sample(320, 25);
    sample(360, 1); // A turn and return between the endpoints invalidates direction.
    sample(400);
    session.end(focus, 430, &ap);
    sample(440);
    assert(snapshot(440).sampleCount == 1 && snapshot(440).trendCount == 3);

    assert(session.begin(450, focus));
    sample(440); // Cached IMU read. The subsequent 140 ms sensor gap is real.
    sample(580);
    session.end(focus, 580, &ap);
    assert(snapshot(580).sampleCount == 1 && snapshot(580).trendCount == 4);

    assert(session.begin(600, focus));
    session.setPlotting(false); // A result from before returning to the picker is obsolete.
    session.setPlotting(true);
    session.end(focus, 720, &ap);
    sample(740);
    assert(snapshot(740).sampleCount == 0 && snapshot(740).trendCount == 4);

    assert(session.begin(750, focus));
    sample(790);
    sample(830);
    sample(870);
    session.end(focus, 880, nullptr); // No receipt must never extend RSSI freshness.
    sample(900);
    assert(snapshot(900).trendCount == 4);
    assert(session.begin(920, focus));
    sample(950);
    session.sample({});
    session.end(focus, 1060, &ap);
    assert(snapshot(1060).sampleCount == 0 && snapshot(1060).trendCount == 5);
}
