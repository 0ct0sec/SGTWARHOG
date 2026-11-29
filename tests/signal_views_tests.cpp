#include "warhog/signal_views.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

using namespace warhog;
using namespace warhog::ui;

namespace {
using Frame = std::array<uint16_t, Width * Height + 2>;
bool equalArea(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int row = 0; row < h; ++row) {
        const int start = 1 + (y + row) * Width + x;
        if (!std::equal(a.begin() + start, a.begin() + start + w, b.begin() + start)) return false;
    }
    return true;
}

signal::TargetList targets() {
    signal::TargetList list;
    list.count = 6;
    for (unsigned i = 0; i < list.count; ++i) {
        auto& ap = list.rows[i];
        ap.bssid = {0x02, 0x01, 0x02, 0x03, 0x04, static_cast<uint8_t>(i)};
        ap.channel = i + 1;
        ap.rssi = -40 - int(i * 3);
        std::snprintf(ap.ssid.data(), ap.ssid.size(), "SAME NAME");
        list.agesMs[i] = 1200 * i;
    }
    return list;
}

void check(bool daylight) {
    SignalViews views;
    SignalViews::Bssid requested{};
    signal::Snapshot s;
    auto list = targets();
    Frame a{};
    a.front() = a.back() = 0xBEEF;
    Canvas c(a.data() + 1);
    c.setDaylight(daylight);
    views.open();
    views.render(c, s, {});
    assert(!views.touch(15, 72, requested));
    views.render(c, s, list);
    assert(!views.touch(12, 83, requested)); // gap immediately below row 0
    assert(views.touch(12, 85, requested) && requested == list.rows[1].bssid);
    views.selectionResult(false);
    assert(views.wantsTargets());
    assert(!views.touch(280, 219, requested)); // next page, before its first paint
    assert(!views.touch(12, 58, requested));
    views.render(c, s, list);
    const auto paintedBssid = list.rows[4].bssid;
    std::swap(list.rows[3], list.rows[4]); // a concurrent scan reordered the source list
    assert(views.touch(12, 58, requested) && requested == paintedBssid);
    views.selectionResult(true);
    assert(views.active() && !views.wantsTargets());
    views.touch(200, 220, requested); // pin THRU

    s.hasTarget = true;
    s.target = list.rows[3];
    s.poseFresh = true;
    s.pose = {true, 1, 0.f, 30.f, 5000};
    s.sectors[1] = {4, -43, 25.f, 30.f, 150};
    s.occupiedSectors = 1;
    s.sampleCount = 4;
    s.trendCount = 3;
    s.trend[0] = -72; s.trend[1] = -60; s.trend[2] = -43;
    views.render(c, s, list);
    const auto right = a;
    s.sectors[1].count = 0;
    views.render(c, s, list);
    const auto emptyThru = a;
    assert(!equalArea(right, emptyThru, 134, 101, 27, 24));
    s.sectors[1].count = 4;
    s.pose.yawDeg = 50.f; s.pose.pitchDeg = 45.f;
    views.render(c, s, list);
    // Turning right moves the recorded field left. Raising the handset
    // incline moves the observation below the center.
    assert(equalArea(a, emptyThru, 134, 101, 27, 24));
    assert(!equalArea(a, emptyThru, 47, 124, 28, 23));
    s.pose.yawDeg = 205;
    views.render(c, s, list);
    assert(equalArea(a, emptyThru, 8, 51, 191, 125)); // sample behind the THRU field
    s.pose.yawDeg = 0; s.pose.pitchDeg = 30;
    s.poseFresh = false;
    views.render(c, s, list);
    assert(equalArea(a, emptyThru, 8, 51, 191, 125));
    assert(equalArea(a, right, 206, 51, 106, 125)); // scalar RSSI survives missing pose
    s.targetAgeMs = signal::SignalFreshMs + 1;
    views.render(c, s, list);
    assert(!equalArea(a, right, 206, 51, 106, 51));

    assert(!views.touch(276, 222, requested)); // RAD
    views.render(c, s, list);
    const auto emptyRad = a;
    s.poseFresh = true;
    s.sectors[1].yawDeg = 180;
    views.render(c, s, list);
    assert(!equalArea(a, emptyRad, 92, 128, 24, 28)); // rear contact remains on RAD
    assert(equalArea(a, emptyRad, 92, 72, 24, 26));
    const auto beforeTilt = a;
    s.pose.pitchDeg = 90;
    views.render(c, s, list);
    assert(equalArea(a, beforeTilt, 8, 51, 191, 125)); // RAD is a plan view
    s.locked = true; s.bestSector = 1;
    views.render(c, s, list);
    assert(!equalArea(a, beforeTilt, 92, 128, 24, 28));
    views.touch(105, 220, requested);
    views.render(c, s, list);
    assert(views.wantsTargets() && views.touch(12, 58, requested));
    views.selectionResult(true);
    views.render(c, s, list);
    assert(!equalArea(a, right, 8, 51, 191, 125)); // returns to the user's last plot
    views.touch(30, 220, requested);
    assert(!views.active());
    assert(a.front() == 0xBEEF && a.back() == 0xBEEF);
}

void postureSwitch() {
    SignalViews views;
    SignalViews::Bssid chosen;
    signal::Snapshot s;
    s.poseFresh = true;
    s.pose = {true, 1, 0, 0, 0};
    auto list = targets();
    Frame frame{};
    Canvas c(frame.data() + 1);
    auto select = [&] {
        views.render(c, s, list);
        assert(views.touch(50, 62, chosen));
        views.selectionResult(true);
        s.hasTarget = true;
        s.target = list.rows[0];
    };
    auto sample = [&](uint64_t ms, float incline) {
        s.pose.ms = ms;
        s.pose.pitchDeg = incline;
        views.render(c, s, list);
        const bool rad = c.readPixel(250, 210) == c.palette().accent;
        assert(rad != (c.readPixel(170, 210) == c.palette().accent));
        return rad;
    };
    views.open();
    select();
    assert(sample(20, 40)); // flat default
    assert(sample(100, 50) && sample(300, 50) && sample(499, 50));
    assert(!sample(500, 50));
    assert(!sample(600, 43) && !sample(800, 48)); // deadband
    assert(!sample(900, 40));
    s.poseFresh = false;
    assert(!sample(1100, 40));
    s.poseFresh = true;
    assert(!sample(1300, 40)); // stale frame interrupted the candidate
    ++s.pose.epoch;
    assert(!sample(1500, 40) && !sample(1700, 40)); // new reference restarts dwell
    assert(sample(1900, 41));
    views.touch(195, 220, chosen); // manual THRU, continues through flat pose
    assert(!sample(2000, 10) && !sample(2200, 10) && !sample(2400, 10));
    views.touch(195, 220, chosen); // tap active tab to return to AUTO
    assert(!sample(2500, 10) && !sample(2700, 10));
    assert(!sample(3200, 10)); // missing pose interval interrupts candidate
    assert(!sample(3400, 10) && sample(3600, 10));
    views.touch(275, 220, chosen); // pin RAD, then leave and reopen
    assert(sample(3700, 85) && sample(3900, 85) && sample(4100, 85));
    views.touch(35, 220, chosen);
    views.open();
    select();
    assert(sample(4200, 85) && sample(4400, 85) && !sample(4600, 85));
    assert(s.target.bssid == chosen);
}
}

int main() {
    check(false);
    check(true);
    postureSwitch();
}
