#include "warhog/signal_plot.hpp"

#include <cassert>
#include <limits>

using namespace warhog;
using namespace warhog::signal;

namespace {
ScanObservation ap(unsigned id, int rssi = -50, int channel = 6) {
    ScanObservation out;
    out.bssid = {2, 0, 0, 0, 0, static_cast<uint8_t>(id)};
    out.ssid[0] = 'A'; // Different radios can advertise the same name.
    out.channel = static_cast<uint16_t>(channel);
    out.rssi = static_cast<int16_t>(rssi);
    return out;
}
Pose pose(uint64_t ms, float yaw = 0, uint32_t epoch = 1) {
    return {true, epoch, yaw, 10, ms};
}
void dwell(Tracker& t, uint64_t ms, float yaw, int dbm) {
    t.focus(ap(1, dbm), ms, pose(ms, yaw));
}
void sweep(Tracker& t) {
    t.observe(ap(1), 0);
    dwell(t, 100, 0, -40);
    dwell(t, 200, 7, -41);
    dwell(t, 300, 37, -49);
    dwell(t, 400, 68, -41);
    dwell(t, 500, 92, -65);
    dwell(t, 600, 120, -66);
}
} // namespace

int main() {
    Tracker catalog;
    assert(!catalog.selected() && !catalog.snapshot(1, {}).hasTarget);
    ScanObservation bad = ap(1);
    bad.bssid[0] = 1;
    catalog.observe(bad, 1);
    assert(!catalog.selected());
    catalog.observe(ap(1, -30), 1);
    for (unsigned i = 2; i <= MaxTargets; ++i) catalog.observe(ap(i, -60), 1);
    auto shown = catalog.targets(1);
    catalog.observe(ap(77, -33), 2); // Reuses the oldest unselected slot.
    assert(catalog.selected()->bssid == ap(1).bssid && catalog.targets(2).count == MaxTargets);
    assert(!catalog.select(shown.rows[1].bssid, 2)); // Frozen picker row was evicted.
    assert(catalog.select(ap(77).bssid, 2));
    auto selected = catalog.snapshot(2, {});
    assert(selected.target.bssid == ap(77).bssid && selected.trendCount == 1 && selected.trend[0] == -33);
    catalog.focus(ap(1, -20), 3, pose(3));
    catalog.focus(ap(77, -20, 11), 3, pose(3));
    assert(catalog.snapshot(3, pose(3)).target.rssi == -33);
    assert(catalog.targets(130000).count == 1 && !catalog.select(ap(1).bssid, 130000));
    assert(catalog.snapshot(130000, {}).targetAgeMs == 129998);

    Tracker picker;
    for (unsigned i = 1; i <= MaxTargets; ++i) picker.observe(ap(i), 7000);
    const auto frozen = picker.targets(8000);
    dwell(picker, 8001, 42, -30);
    picker.observe(ap(99, -30), 8002);
    const auto originalMs = 8000 - frozen.agesMs[1];
    assert(!picker.select(frozen.rows[1].bssid, 8003));
    assert(!picker.selectDisplayed(frozen.rows[1], 8004, 8003));
    assert(picker.selectDisplayed(frozen.rows[1], originalMs, 8003));
    auto picked = picker.snapshot(8003, pose(8003));
    assert(picked.target.bssid == ap(2).bssid && picked.targetAgeMs == 1003);
    assert(picked.trendCount == 1 && picked.trend[0] == -50 && !picked.sampleCount);
    assert(picker.targets(8003).count == MaxTargets);
    picker.observe(ap(2, -66, 11), 8500); // A rediscovered row wins over its old screen data.
    assert(picker.selectDisplayed(frozen.rows[1], originalMs, 8501));
    assert(picker.selected()->channel == 11 && picker.snapshot(8501, {}).targetAgeMs == 1);
    assert(!picker.selectDisplayed(ap(101), originalMs, 130000));
    assert(picker.selected()->bssid == ap(2).bssid);

    Tracker t;
    sweep(t); // Second potential lobe is within 1 dB of the peak.
    auto snapshot = t.snapshot(600, pose(600));
    assert(snapshot.sampleCount == 6 && snapshot.occupiedSectors == 5 && snapshot.coverageDeg == 120);
    assert(!snapshot.locked && snapshot.bestSector == -1);
    // Losing the competing sample in silence cannot promote a new lock.
    Tracker aging;
    aging.observe(ap(1), 1);
    dwell(aging, 100, 68, -41);
    dwell(aging, 1000, 0, -40);
    dwell(aging, 1100, 7, -42);
    dwell(aging, 1200, 35, -46);
    dwell(aging, 1300, 65, -55);
    dwell(aging, 1400, 95, -65);
    dwell(aging, 1500, 120, -66);
    assert(!aging.snapshot(30500, pose(30500)).locked);
    dwell(aging, 30501, 8, -41);
    snapshot = aging.snapshot(30501, pose(30501, -90));
    assert(snapshot.locked && snapshot.bestSector == 0 && snapshot.pose.yawDeg == 270);
    assert(snapshot.sectors[0].peakDb == -40 && snapshot.sectors[0].ageMs == 29501);
    assert(!aging.snapshot(30999, pose(30800)).poseFresh);
    assert(!aging.snapshot(31000, pose(31000, 0, 2)).sampleCount);
    assert(!aging.snapshot(31001, pose(31001)).locked); // An expired core cannot silently move to a weaker peak.
    assert(!aging.snapshot(32000, pose(32000)).locked); // Earliest supporting sectors expired.

    Tracker narrow;
    narrow.observe(ap(1), 1);
    dwell(narrow, 10, 29.8f, -40);
    dwell(narrow, 20, 29.9f, -42);
    dwell(narrow, 30, 31, -48);
    dwell(narrow, 40, 60.1f, -55);
    dwell(narrow, 50, 89.9f, -58);
    dwell(narrow, 60, 90.1f, -62);
    snapshot = narrow.snapshot(60, pose(60));
    assert(!snapshot.locked && snapshot.coverageDeg == 60 && snapshot.occupiedSectors == 4);
    // A single anomalously strong sample cannot lock the lobe.
    dwell(narrow, 70, 150, -22);
    assert(!narrow.snapshot(70, pose(70)).locked);
    dwell(narrow, 70, 150, -22);
    assert(narrow.snapshot(70, pose(70)).sampleCount == 7);
    dwell(narrow, 80, 151, -24);
    assert(narrow.snapshot(80, pose(80)).bestSector == 5);
    dwell(narrow, 90, 331, -25);
    assert(!narrow.snapshot(90, pose(90)).locked); // Within 3 dB in the opposite sector.

    // Focus retains scalar RSSI when the angle is missing, stale, non-finite,
    // or from an unusable reference. Full sweeps never cast directional votes.
    Tracker carrier;
    carrier.observe(ap(1), 0);
    carrier.focus(ap(1, -44), 200, pose(1));
    carrier.focus(ap(1, -43), 201, pose(201, std::numeric_limits<float>::infinity()));
    carrier.focus(ap(1, -40), 202, {});
    carrier.focus(ap(1, -39), 203, pose(203, 30, 0));
    carrier.observe(ap(1, -38), 204);
    snapshot = carrier.snapshot(205, pose(205));
    assert(snapshot.sampleCount == 0 && snapshot.trendCount == 6 && snapshot.target.rssi == -38);
    dwell(carrier, 205, -30, -36);
    assert(carrier.snapshot(205, pose(205)).sectors[11].yawDeg == 330);
    carrier.focus(ap(1, -50), 206, pose(206, 5, 2));
    snapshot = carrier.snapshot(206, pose(206, 70, 2));
    assert(snapshot.sampleCount == 1 && snapshot.sectors[0].count == 1 && !snapshot.sectors[11].count);
    carrier.observe(ap(1, -55, 11), 207); // The same BSSID now uses another channel.
    snapshot = carrier.snapshot(207, pose(207, 0, 2));
    assert(snapshot.sampleCount == 0 && snapshot.trendCount == 1 && snapshot.trend[0] == -55);

    Tracker wrapped;
    wrapped.observe(ap(1), 0);
    for (unsigned i = 1; i <= 140; ++i)
        dwell(wrapped, i, static_cast<float>(i % 360), -static_cast<int>(i % 80));
    snapshot = wrapped.snapshot(140, pose(140));
    assert(snapshot.sampleCount == 96 && snapshot.trendCount == TrendSize);
    assert(snapshot.trend[0] == -(109 % 80) && snapshot.trend.back() == -(140 % 80));
    wrapped.resetDirection();
    assert(!wrapped.snapshot(141, pose(141)).sampleCount && wrapped.snapshot(141, {}).trendCount == TrendSize);

    Tracker field;
    field.observe(ap(1), 0);
    auto lower = pose(100, 12);
    lower.pitchDeg = 20;
    field.focus(ap(1, -40), 100, lower);
    auto upper = pose(200, 14);
    upper.pitchDeg = 67;
    field.focus(ap(1, -60), 200, upper);
    lower.ms = 300;
    lower.yawDeg = 15;
    field.focus(ap(1, -70), 300, lower);
    snapshot = field.snapshot(350, pose(350, 180));
    assert(snapshot.cellCount == 2 && snapshot.occupiedSectors == 1 && snapshot.pose.yawDeg == 180);
    assert(snapshot.cells[0].count == 2 && snapshot.cells[0].peakDb == -40 && snapshot.cells[0].ageMs == 250);
    assert(snapshot.cells[1].inclineDegX10 == 670 && snapshot.cells[1].peakDb == -60);
    assert(snapshot.sectors[0].peakDb == -40 && snapshot.sectors[0].yawDeg == 12 && snapshot.sectors[0].ageMs == 250);
    const auto& latest = snapshot.sectors[0];
    assert(latest.latestDb == -70 && latest.latestYawDeg == 15 && latest.latestAgeMs == 50);
    assert(field.snapshot(30201, pose(30201)).cellCount == 1);
    assert(field.snapshot(30301, pose(30301)).cellCount == 0);
    field.observe(ap(2), 30302);
    assert(field.select(ap(2).bssid, 30302) && !field.snapshot(30302, pose(30302)).cellCount);
}
