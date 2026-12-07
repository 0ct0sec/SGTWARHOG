#include "warhog/signal_plot.hpp"

#include <cassert>
#include <cmath>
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
bool listed(const Tracker& t, unsigned id, uint64_t now) {
    static TargetList list; // Filled in place, as firmware fills it.
    list.count = 99;
    t.targets(now, list);
    assert(list.count <= MaxTargets);
    for (unsigned i = 0; i < list.count; ++i)
        if (list.rows[i].bssid == ap(id).bssid) return true;
    return false;
}
// Network 1, heard at ms and picked, as every plot begins.
void heardAndPicked(Tracker& t, uint64_t ms = 0, int rssi = -50) {
    t.observe(ap(1, rssi), ms);
    assert(t.select(ap(1).bssid, ms));
}
void sweep(Tracker& t) {
    heardAndPicked(t);
    dwell(t, 100, 0, -40);
    dwell(t, 200, 7, -41);
    dwell(t, 300, 37, -49);
    dwell(t, 400, 68, -41);
    dwell(t, 500, 92, -65);
    dwell(t, 600, 120, -66);
}
// The level a turned unit reads of a network that lies toward one heading.
int toward(float heading, float yaw, int mean = -55, int swing = 16) {
    return static_cast<int>(std::lround(mean + swing * 0.5f * std::cos((yaw - heading) * 0.01745329252f)));
}
bool nearTurn(float deg, float wanted, float within) {
    return std::abs(std::remainder(deg - wanted, 360.0f)) <= within;
}
} // namespace

int main() {
    Tracker catalog;
    assert(!catalog.selected() && !catalog.snapshot(1, {}).hasTarget);
    ScanObservation bad = ap(1);
    bad.bssid[0] = 1;
    catalog.observe(bad, 1);
    assert(!catalog.selected());
    // Hearing a network selects nothing. The list marks only a network that was picked.
    catalog.observe(ap(1, -30), 1);
    assert(!catalog.selected() && !catalog.snapshot(1, {}).hasTarget && catalog.targets(1).count == 1);
    assert(catalog.select(ap(1).bssid, 1) && catalog.snapshot(1, {}).hasTarget);
    assert(catalog.snapshot(1, {}).trendCount == 1 && catalog.snapshot(1, {}).trend[0] == -30);
    for (unsigned i = 2; i <= MaxTargets; ++i) catalog.observe(ap(i, -60), 1);
    auto shown = catalog.targets(1);
    catalog.observe(ap(77, -33), 2); // Takes the place of the weakest network that is not selected.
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
    assert(picker.select(ap(1).bssid, 7000));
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

    // The operator pressed a supported row while discovery heard it move to channel 14.
    // Reject the new channel before replacing the current target or clearing its readings.
    const auto supported = [](int mhz) { return mhz >= 2400 && mhz <= 2483; };
    const auto pressed = ap(99, -62, 6);
    picker.observe(pressed, 8600);
    picker.observe(ap(99, -58, 14), 8700);
    const auto before = picker.snapshot(8700, {});
    assert(picker.selectDisplayed(pressed, 8600, 8700, supported) == TargetPick::Unavailable);
    const auto after = picker.snapshot(8700, {});
    assert(after.target.bssid == before.target.bssid && after.trend == before.trend);
    assert(picker.selectDisplayed(ap(111, -54, 14), 8600, 8700, supported) == TargetPick::Unavailable);
    assert(picker.selected()->bssid == before.target.bssid);
    assert(picker.selectDisplayed(pressed, 8600, 8700)); // Wardrive can plot channel 14.
    assert(picker.selected()->channel == 14);

    // A full catalog keeps its strongest. A network new to it takes the place of the
    // weakest, and only if it is 8 dB stronger: one heard a moment ago does not push out a
    // strong one heard a pass ago, and one reading a few dB up does not turn the last page over.
    static_assert(MaxTargets == 48);
    Tracker full;
    for (unsigned i = 1; i <= MaxTargets; ++i) full.observe(ap(i, -40 - int(i)), 1000 + i);
    assert(full.targets(2000).count == MaxTargets && !full.selected()); // And none of them is selected.
    full.observe(ap(100, -88), 2000); // As weak as the weakest, which is network 48 at -88.
    full.observe(ap(101, -95), 2000);
    assert(!listed(full, 100, 2000) && !listed(full, 101, 2000) && listed(full, 48, 2000));
    full.observe(ap(102, -81), 2001); // Seven above it.
    assert(!listed(full, 102, 2001) && listed(full, 48, 2001));
    full.observe(ap(103, -80), 2001);
    assert(listed(full, 103, 2001) && !listed(full, 48, 2001));
    assert(listed(full, 1, 2001) && listed(full, 2, 2001) && listed(full, 47, 2001)); // The oldest stay.
    assert(full.targets(2001).count == MaxTargets);
    // The selected network keeps its place, however weak. Of equally weak ones the one
    // heard longest ago goes: network 3, once 2 has been heard again.
    Tracker held;
    heardAndPicked(held, 1000, -95);
    for (unsigned i = 2; i <= MaxTargets; ++i) held.observe(ap(i, -50), 1000 + i);
    held.observe(ap(2, -50), 1500);
    held.observe(ap(200, -50), 2000);
    assert(!listed(held, 200, 2000));
    held.observe(ap(201, -42), 2000);
    assert(listed(held, 201, 2000) && listed(held, 1, 2000) && listed(held, 2, 2000) && !listed(held, 3, 2000));
    assert(listed(held, 4, 2000) && held.targets(2000).count == MaxTargets);
    assert(held.selected()->bssid == ap(1).bssid && held.selected()->rssi == -95);
    // A network unheard past the catalog's age is no longer listed, and gives its place to
    // anything. Network 4 was heard at 1004 and 5 at 1005.
    assert(held.targets(121005).count == MaxTargets - 1 && !listed(held, 4, 121005) && listed(held, 5, 121005));
    held.observe(ap(210, -99), 121005);
    assert(listed(held, 210, 121005) && held.targets(121005).count == MaxTargets);
    held.observe(ap(211, -99), 121005); // No place has gone stale now, and it is no stronger than the weakest.
    assert(!listed(held, 211, 121005) && held.targets(121005).count == MaxTargets);
    // At exactly the catalog's age a network is still listed and still holds its place.
    Tracker edge;
    for (unsigned i = 1; i <= MaxTargets; ++i) edge.observe(ap(i, -50), 1000);
    edge.observe(ap(220, -60), 121000);
    assert(!listed(edge, 220, 121000) && edge.targets(121000).count == MaxTargets);
    edge.observe(ap(220, -60), 121001);
    assert(listed(edge, 220, 121001));
    // A network dated before the catalog's own entries finds none of them stale.
    Tracker early;
    for (unsigned i = 1; i <= MaxTargets; ++i) early.observe(ap(i, -50), 500000);
    early.observe(ap(230, -60), 1000);
    assert(!listed(early, 230, 500000) && early.targets(500000).count == MaxTargets);

    // Six readings across a third of a turn are enough to fit and too few to show a
    // bearing: that takes 210 degrees of arc. The strongest reading decides nothing.
    Tracker t;
    sweep(t);
    auto snapshot = t.snapshot(600, pose(600));
    assert(snapshot.sampleCount == 6 && snapshot.occupiedSectors == 5 && snapshot.coverageDeg == 120);
    assert(snapshot.bearing.valid && snapshot.bearing.bins == 6 && snapshot.bearing.arcDeg == 120);
    assert(!snapshot.locked && !snapshot.bearing.locked && snapshot.sectors[0].peakDb == -40);
    // Under a quarter turn there is no fit at all.
    Tracker narrow;
    heardAndPicked(narrow, 1);
    dwell(narrow, 10, 29.8f, -40);
    dwell(narrow, 20, 29.9f, -42);
    dwell(narrow, 30, 35, -48);
    dwell(narrow, 40, 60.1f, -55);
    dwell(narrow, 50, 80, -58);
    dwell(narrow, 60, 90.1f, -62);
    snapshot = narrow.snapshot(60, pose(60));
    assert(!snapshot.locked && snapshot.coverageDeg == 60 && snapshot.occupiedSectors == 4);
    assert(!snapshot.bearing.valid && snapshot.bearing.bins == 5 && snapshot.bearing.arcDeg == 60);

    // A whole turn past a network that lies toward 40 degrees, a reading every ten. The
    // bearing is fitted to all of them and stands at the level the fit expects there.
    Tracker round;
    heardAndPicked(round, 1);
    for (unsigned i = 0; i < 36; ++i) dwell(round, 1000 + i * 400, float(i * 10), toward(40, float(i * 10)));
    constexpr uint64_t turned = 1000 + 35 * 400;
    snapshot = round.snapshot(turned, pose(turned, -90));
    assert(snapshot.locked && snapshot.bearing.locked && snapshot.pose.yawDeg == 270);
    assert(nearTurn(snapshot.bearing.deg, 40, 1) && snapshot.bearing.bins == 36 && snapshot.bearing.arcDeg == 350);
    assert(std::abs(snapshot.bearing.peakDb() + 47) < 0.5f && snapshot.bearing.inclineDeg == 10);
    assert(snapshot.bearingAgeMs == 0 && snapshot.sampleCount == 36 && snapshot.occupiedSectors == 12);
    // A turn made in one place stays usable at rest. Walking upwards past its
    // baseline, or losing the position reference, retires that site's fit.
    {
        static DirectionSweep local;
        static DirectionPlot report;
        Pose at = pose(100);
        at.position = {11, 0, 0, 0};
        for (int yaw = 0; yaw < 360; yaw += 10) {
            at.ms += 100;
            at.yawDeg = float(yaw);
            local.observe(toward(40, at.yawDeg), at.ms, at);
        }
        local.project(at.ms, at, report);
        assert(report.locked && !report.bearing.walking);
        // A delayed probe from a different yaw reference cannot erase a newer sweep.
        auto late = at;
        late.epoch = 9;
        late.ms -= 20;
        local.observe(-54, late.ms, late);
        local.project(at.ms, at, report);
        assert(report.locked && report.bearing.bins == 36);
        auto moved = at;
        moved.position.upM = 1.2f;
        local.project(moved.ms, moved, report);
        assert(!report.locked);
        auto lost = at;
        lost.position = {};
        local.project(lost.ms, lost, report);
        assert(!report.locked);
        moved.ms += 100;
        local.observe(-54, moved.ms, moved);
        local.project(moved.ms, moved, report);
        assert(!report.locked && report.bearing.bins == 1);
        // A delayed miss from the previous site cannot revive it.
        local.miss(at.ms, at);
        local.project(moved.ms, moved, report);
        assert(report.bearing.bins == 1);
        // A miss can be the first event at a new site. Even a received frame
        // newer than the last reception can have been captured before that miss.
        auto nextSite = moved;
        nextSite.ms += 60;
        nextSite.position.rightM += 2;
        local.miss(nextSite.ms, nextSite);
        auto delayed = moved;
        delayed.ms += 25;
        local.observe(-87, delayed.ms, delayed);
        local.project(nextSite.ms, delayed, report);
        assert(!report.bearing.bins);
        lost.ms = moved.ms + 100;
        local.observe(-52, lost.ms, lost);
        local.project(lost.ms, lost, report);
        assert(report.bearing.bins == 1);
    }
    // The lock was given at the 210th degree of the turn and not before.
    Tracker partial;
    heardAndPicked(partial, 1);
    for (unsigned i = 0; i <= 20; ++i) dwell(partial, 1000 + i * 400, float(i * 10), toward(40, float(i * 10)));
    assert(!partial.snapshot(9000, pose(9000)).locked && partial.snapshot(9000, pose(9000)).bearing.arcDeg == 200);
    dwell(partial, 9400, 210, toward(40, 210));
    assert(partial.snapshot(9400, pose(9400)).locked && partial.snapshot(9400, pose(9400)).bearing.arcDeg == 210);
    // A plot holds through a pose up to a second old and no older.
    assert(round.snapshot(turned + 999, pose(turned - 1)).poseFresh && round.snapshot(turned + 999, pose(turned - 1)).locked);
    snapshot = round.snapshot(turned + 999, pose(turned - 2));
    assert(!snapshot.poseFresh && !snapshot.sampleCount && !snapshot.locked && !snapshot.bearing.valid);
    // Another IMU reference cannot read this one's sweep back.
    snapshot = round.snapshot(turned + 1000, pose(turned + 1000, 0, 2));
    assert(!snapshot.sampleCount && !snapshot.locked && !snapshot.bearing.bins);
    // In silence the bearing ages, and time alone takes the lock away: a heading read
    // thirty seconds ago is gone, and with fifteen of them gone too little arc is left.
    snapshot = round.snapshot(36599, pose(36599));
    assert(snapshot.locked && snapshot.bearingAgeMs == 36599 - turned && snapshot.bearing.arcDeg == 210);
    assert(nearTurn(snapshot.bearing.deg, 40, 2));
    snapshot = round.snapshot(36600, pose(36600));
    assert(!snapshot.locked && snapshot.bearing.valid && snapshot.bearing.arcDeg == 200 && snapshot.bearing.bins == 21);
    assert(!round.snapshot(45400, pose(45400)).bearing.bins && !round.snapshot(45400, pose(45400)).sampleCount);
    // Starting the sweep again starts the fit again.
    Tracker cleared;
    heardAndPicked(cleared, 1);
    for (unsigned i = 0; i < 36; ++i) dwell(cleared, 1000 + i * 400, float(i * 10), toward(40, float(i * 10)));
    cleared.resetDirection();
    assert(!cleared.snapshot(turned, pose(turned)).bearing.bins);
    dwell(cleared, turned + 1, 90, -50);
    assert(cleared.snapshot(turned + 1, pose(turned + 1)).bearing.bins == 1);

    // A beacon that was due and not heard bears on the fit of a faint network, as a
    // reading at the level where beacons stop decoding, and enters nothing else.
    {
        static DirectionSweep faint, plain;
        static DirectionPlot leaning, straight;
        for (unsigned i = 0; i < 72; ++i) {
            const float yaw = float(i * 5);
            const uint64_t ms = 1000 + i * 100;
            const Pose at{true, 1, yaw, 20, ms};
            if (yaw >= 250 && yaw <= 330) {
                faint.miss(ms, at);
                faint.miss(ms, at);
                faint.miss(ms, at);
                // One that cannot be placed is not counted: no pose, or one too old for it.
                plain.miss(ms, {});
                plain.miss(ms, {true, 1, yaw, 20, ms - PoseFreshMs - 1});
            }
            const auto dbm = static_cast<int8_t>(toward(137, yaw, -88, 6));
            faint.observe(dbm, ms, at);
            plain.observe(dbm, ms, at);
        }
        faint.project(8100, {true, 1, 0, 0, 8100}, leaning);
        plain.project(8100, {true, 1, 0, 0, 8100}, straight);
        assert(straight.locked && nearTurn(straight.bearing.deg, 137, 2));
        assert(leaning.locked && nearTurn(leaning.bearing.deg, 125, 3) && leaning.bearing.swingDb > straight.bearing.swingDb + 2);
        assert(leaning.sampleCount == straight.sampleCount && leaning.cellCount == straight.cellCount);
        assert(leaning.cellCount == 72 && leaning.cells[50].peakDb == straight.cells[50].peakDb);
    }

    // Focus retains scalar RSSI when the angle is missing, stale, non-finite,
    // or from an unusable reference. Full sweeps never cast directional votes.
    Tracker carrier;
    heardAndPicked(carrier);
    carrier.focus(ap(1, -44), 200, pose(1));
    carrier.focus(ap(1, -43), 201, pose(201, std::numeric_limits<float>::infinity()));
    carrier.focus(ap(1, -40), 202, {});
    carrier.focus(ap(1, -39), 203, pose(203, 30, 0));
    carrier.observe(ap(1, -38), 204);
    snapshot = carrier.snapshot(205, pose(205));
    assert(snapshot.sampleCount == 0 && snapshot.trendCount == 6 && snapshot.target.rssi == -38);
    assert(!snapshot.bearing.bins); // Nor does a reading without an angle bear on the bearing.
    dwell(carrier, 205, -30, -36);
    assert(carrier.snapshot(205, pose(205)).sectors[11].yawDeg == 330);
    carrier.focus(ap(1, -50), 206, pose(206, 5, 2));
    snapshot = carrier.snapshot(206, pose(206, 70, 2));
    assert(snapshot.sampleCount == 1 && snapshot.sectors[0].count == 1 && !snapshot.sectors[11].count);
    carrier.observe(ap(1, -55, 11), 207); // The same BSSID now uses another channel.
    snapshot = carrier.snapshot(207, pose(207, 0, 2));
    assert(snapshot.sampleCount == 0 && snapshot.trendCount == 1 && snapshot.trend[0] == -55);

    Tracker wrapped;
    heardAndPicked(wrapped);
    for (unsigned i = 1; i <= 300; ++i)
        dwell(wrapped, i, static_cast<float>(i % 360), -static_cast<int>(i % 80));
    snapshot = wrapped.snapshot(300, pose(300));
    assert(snapshot.sampleCount == 256 && snapshot.trendCount == TrendSize);
    assert(snapshot.trend[0] == -(269 % 80) && snapshot.trend.back() == -(300 % 80));
    // The field outlasts the sectors' ring: a reading per degree of a 300-degree turn stands in 61 cells.
    assert(snapshot.cellCount == 61 && snapshot.cells[0].yawDegX10 == 10 && snapshot.cells[1].yawDegX10 == 30);
    wrapped.resetDirection();
    assert(!wrapped.snapshot(301, pose(301)).sampleCount && wrapped.snapshot(301, {}).trendCount == TrendSize);
    assert(!wrapped.snapshot(301, pose(301)).cellCount);
    dwell(wrapped, 302, 90, -50); // Nothing of the old field comes back with the next reading.
    assert(wrapped.snapshot(302, pose(302)).cellCount == 1);

    Tracker field;
    heardAndPicked(field);
    auto lower = pose(100, 12);
    lower.pitchDeg = 20;
    field.focus(ap(1, -40), 100, lower);
    auto upper = pose(200, 14);
    upper.pitchDeg = 67;
    field.focus(ap(1, -60), 200, upper);
    lower.ms = 300;
    lower.yawDeg = 11;
    field.focus(ap(1, -70), 300, lower);
    snapshot = field.snapshot(350, pose(350, 180));
    // Yaw 11 and 12 share the 5-degree cell around 10. Yaw 14 stands in the next one.
    assert(snapshot.cellCount == 2 && snapshot.occupiedSectors == 1 && snapshot.pose.yawDeg == 180);
    assert(snapshot.cells[0].count == 2 && snapshot.cells[0].peakDb == -40 && snapshot.cells[0].ageDs == 2);
    assert(snapshot.cells[0].yawDegX10 == 120 && snapshot.cells[0].inclineDegX10 == 200);
    assert(snapshot.cells[1].inclineDegX10 == 670 && snapshot.cells[1].peakDb == -60);
    assert(snapshot.sectors[0].peakDb == -40 && snapshot.sectors[0].yawDeg == 12 && snapshot.sectors[0].ageMs == 250);
    const auto& latest = snapshot.sectors[0];
    assert(latest.latestDb == -70 && latest.latestYawDeg == 11 && latest.latestAgeMs == 50);
    // The sectors forget after thirty seconds. The field stands for two minutes.
    snapshot = field.snapshot(30301, pose(30301));
    assert(!snapshot.sampleCount && snapshot.cellCount == 2 && snapshot.cells[0].ageDs == 302);
    assert(field.snapshot(120100, pose(120100)).cellCount == 2);
    assert(field.snapshot(120101, pose(120101)).cellCount == 1);
    assert(field.snapshot(120201, pose(120201)).cellCount == 0);
    // A stronger reading stands for its direction for ten seconds. After that the
    // direction reads whatever it reads now, and equal readings keep the newest pose.
    lower.yawDeg = 12;
    auto again = [&](uint64_t ms, int dbm) {
        lower.ms = ms;
        field.focus(ap(1, dbm), ms, lower);
        return field.snapshot(ms, pose(ms)).cells[0];
    };
    assert(again(200000, -40).count == 1);
    assert(again(205000, -70).peakDb == -40 && again(209999, -55).ageDs == 99);
    lower.yawDeg = 9;
    auto cell = again(210001, -70);
    assert(cell.peakDb == -70 && cell.count == 4 && cell.ageDs == 0 && cell.yawDegX10 == 90);
    lower.yawDeg = 8;
    cell = again(210100, -70);
    assert(cell.count == 5 && cell.yawDegX10 == 80);
    for (unsigned i = 0; i < 300; ++i) cell = again(210200 + i, -70);
    assert(cell.count == 255 && field.snapshot(210500, pose(210500)).cellCount == 1);
    // A cell left to expire starts its count again.
    assert(again(340000, -90).count == 1);
    field.observe(ap(2), 340001);
    assert(field.select(ap(2).bssid, 340001) && !field.snapshot(340001, pose(340001)).cellCount);
    // Every direction has a cell: a reading in each stands at once.
    DirectionSweep whole;
    uint64_t at = 0;
    for (unsigned yaw = 0; yaw < 360; yaw += FieldCellDeg)
        for (int incline = -90; incline < 90; incline += FieldCellDeg) {
            Pose facing{true, 1, float(yaw), float(incline) + 2, ++at};
            whole.observe(-50, at, facing);
        }
    static DirectionPlot filled;
    whole.project(at, {true, 1, 0, 0, at}, filled);
    assert(filled.cellCount == MaxFieldCells && filled.sampleCount == 256);
}
