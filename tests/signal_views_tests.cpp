#include "warhog/signal_views.hpp"
#include "warhog/spectrum_ui.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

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

// The mode key in the heading row's corner, the rows of its sheet and a question's answers.
constexpr int KeyX = 292, KeyY = 33, ModeRowX = 160, WardriveRowY = 112, VisionRowY = 147, SpectrumRowY = 182, FpvRowY = 217;
constexpr int KeepX = 40, ProceedX = 240, AnswerY = 215;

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

// A sweep with a bearing: the heading and incline its fit gives, the level the fit expects
// there, how long since a reading bore on it and how far to either side it may be out.
void lockAt(signal::DirectionPlot& plot, float yaw, int db, float incline = 0, uint32_t ageMs = 0, float sigma = 0) {
    plot.locked = plot.bearing.valid = plot.bearing.locked = true;
    plot.bearing.deg = yaw;
    plot.bearing.inclineDeg = incline;
    plot.bearing.sigmaDeg = sigma;
    plot.bearing.meanDb = float(db);
    plot.bearing.swingDb = 0;
    plot.bearingAgeMs = ageMs;
}
// On the strongest reading of one sector, where the checks of the marks expect it.
void lockOn(signal::DirectionPlot& plot, unsigned sector) {
    const auto& at = plot.sectors[sector];
    lockAt(plot, at.yawDeg, at.peakDb, at.pitchDeg, at.ageMs);
}
void unlock(signal::DirectionPlot& plot) { plot.locked = plot.bearing.locked = false; }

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
    // The list carries the owner's failure in its caption row. A pick that expired says so first.
    views.render(c, s, list);
    const auto expired = a;
    assert(!views.touch(80, 219, requested)); // Disabled PREV preserves the failure and the rows.
    assert(views.touch(12, 58, requested) && requested == list.rows[0].bssid);
    views.render(c, s, list, false, "VISION BOOT FAILED / RETRY");
    assert(a == expired);
    {
        SignalViews fresh;
        fresh.open();
        fresh.render(c, s, list);
        const auto plain = a;
        assert(!equalArea(plain, expired, 8, 189, 304, 12));
        fresh.render(c, s, list, false, "VISION BOOT FAILED / RETRY");
        assert(!equalArea(plain, a, 8, 189, 304, 12) && !equalArea(expired, a, 16, 189, 296, 12));
        assert(equalArea(plain, a, 0, 0, 320, 189) && equalArea(plain, a, 0, 204, 320, 36));
        fresh.render(c, s, list, false, "");
        assert(a == plain);
    }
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
    s.cellCount = 1;
    s.cells[0] = {250, 300, -43, 4, 150};
    s.occupiedSectors = 1;
    s.sampleCount = 4;
    s.trendCount = 3;
    s.trend[0] = -72; s.trend[1] = -60; s.trend[2] = -43;
    views.render(c, s, list);
    const auto right = a;
    views.touch(251, 31, requested);
    assert(views.takeRawChannel() == 0);
    views.render(c, s, list, true);
    {
        // The button beside a Recon plot names what the instrument image adds to it. It
        // ends four columns short of the mode key.
        Frame b = right;
        Canvas reference(b.data() + 1);
        reference.setDaylight(daylight);
        theme::drawButton(reference, 186, 20, 82, 27, "ADD RAW I/Q", true, false, true);
        assert(!equalArea(a, right, 186, 20, 82, 27) && equalArea(a, b, 186, 20, 86, 27));
    }
    // The way there leaves Wardrive, so the button asks first. leavingWardrive follows the sheet.
    views.touch(251, 31, requested);
    assert(views.asking() && views.takeRawChannel() == 0);
    views.touch(240, 215, requested);
    assert(!views.asking() && views.takeRawChannel() == s.target.channel && views.takeRawChannel() == 0);
    s.sectors[1].count = 0;
    s.cellCount = 0;
    views.render(c, s, list);
    const auto emptyThru = a;
    assert(!equalArea(right, emptyThru, 134, 101, 27, 24));
    s.sectors[1].count = 4;
    s.cellCount = 1;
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
    assert(equalArea(a, right, 206, 51, 106, 96)); // scalar RSSI and its history survive a missing pose
    assert(!equalArea(a, right, 213, 148, 92, 22)); // the sweep totals below them are unknown
    s.targetAgeMs = signal::SignalFreshMs + 1;
    views.render(c, s, list);
    assert(!equalArea(a, right, 206, 51, 106, 51));

    assert(!views.touch(276, 222, requested)); // RAD
    s.poseFresh = true;
    s.sectors[1].count = 0;
    views.render(c, s, list);
    const auto emptyRad = a;
    s.sectors[1].count = 4;
    s.sectors[1].yawDeg = 180;
    views.render(c, s, list);
    assert(equalArea(a, emptyRad, 8, 51, 191, 114)); // rear reading only gets an out-of-fan cue
    assert(!equalArea(a, emptyRad, 8, 166, 150, 8));
    s.sectors[1].yawDeg = 0;
    views.render(c, s, list);
    assert(!equalArea(a, emptyRad, 96, 98, 16, 17)); // measured contact dead ahead
    const auto beforeTilt = a;
    s.pose.pitchDeg = 90;
    views.render(c, s, list);
    assert(equalArea(a, beforeTilt, 8, 51, 304, 125)); // RAD is a plan view, and so is its panel
    lockOn(s, 1);
    views.render(c, s, list);
    assert(!equalArea(a, beforeTilt, 96, 98, 16, 17));
    s.sectors[1].yawDeg = -70;
    lockOn(s, 1);
    views.render(c, s, list);
    assert(!equalArea(a, emptyRad, 44, 134, 18, 18));
    s.sectors[1].yawDeg = -70.1f;
    lockOn(s, 1);
    views.render(c, s, list);
    assert(equalArea(a, emptyRad, 44, 134, 18, 18));
    views.touch(105, 220, requested);
    views.render(c, s, list);
    assert(views.wantsTargets() && views.touch(12, 58, requested));
    views.selectionResult(true);
    views.render(c, s, list);
    assert(!equalArea(a, right, 8, 51, 191, 125)); // returns to the user's last plot
    // Once another network could launch the instrument, PLOT still returns locally to this one.
    views.setHandoff(true);
    const auto previousPlot = a;
    views.touch(30, 220, requested);
    assert(views.wantsTargets());
    views.render(c, s, list);
    Frame rail{};
    Canvas reference(rail.data() + 1);
    reference.setDaylight(daylight);
    const theme::RailItem lastPage[] = {{0, "PLOT"}, {107, "PREV"}, {214, "NEXT", false, false}};
    theme::drawRail(reference, 204, lastPage, 3);
    assert(equalArea(a, rail, 0, 204, Width, Height - 204));
    assert(!views.touch(107, 219, requested)); // PREV at its first column.
    views.render(c, s, list);
    assert(!views.touch(214, 219, requested)); // NEXT, then PLOT at its last column.
    views.render(c, s, list);
    const auto previousPick = requested;
    assert(!views.touch(106, 219, requested) && !views.wantsTargets() && !views.asking());
    assert(requested == previousPick && !views.takeRawChannel());
    views.render(c, s, list);
    assert(a == previousPlot);
    // WARDRIVE on the mode sheet is the way out.
    views.touch(30, 220, requested);
    views.render(c, s, list);
    views.touch(KeyX, KeyY, requested);
    assert(views.choosingMode() && views.active());
    views.touch(ModeRowX, WardriveRowY, requested);
    assert(!views.active() && !views.choosingMode());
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
        const bool rad = c.readPixel(228, 213) == c.palette().accent;
        assert(rad != (c.readPixel(121, 213) == c.palette().accent));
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
    views.touch(KeyX, KeyY, chosen);
    views.touch(ModeRowX, WardriveRowY, chosen);
    assert(!views.active());
    views.open();
    select();
    assert(sample(4200, 85) && sample(4400, 85) && !sample(4600, 85));
    assert(s.target.bssid == chosen);
}

void rawField(bool daylight) {
    SignalViews views;
    views.openRaw();
    Frame frame{};
    frame.front() = frame.back() = 0xBEEF;
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    signal::RawSnapshot s;
    s.centerMHz = 5180; s.rateMHz = 20;
    s.poseFresh = true; s.pose = {true, 1, 0, 30, 100};
    views.touchRaw(201, 220);
    views.renderRaw(c, s);
    const Frame empty = frame;
    Frame reference{};
    Canvas chart(reference.data() + 1);
    const auto& p = c.palette();
    chart.clear(p.panel);
    chart.text(224, 113, "0", p.secondary);
    chart.text(212, 133, "-90", p.secondary);
    assert(equalArea(frame, reference, 212, 113, 19, 28));
    assert(equalArea(frame, reference, 234, 116, 71, 21)); // No trace before a burst.
    chart.text(212, 144, "PEAK -- dBFS", p.muted);
    assert(equalArea(frame, reference, 212, 144, 94, 8));
    s.hasBurst = s.fresh = true;
    s.acDbfs = -42; s.peakDbfs = -51;
    s.ageMs = 24; s.gainIndex = 41;
    s.fft.fill(-80); s.fft[33] = -32;
    s.cellCount = 2;
    s.cells[0] = {200, 80, -46, 3, 80};
    s.cells[1] = {200, 570, -30, 5, 20};
    s.sampleCount = 8;
    views.renderRaw(c, s);
    const Frame live = frame;
    chart.clear(p.panel);
    chart.text(212, 144, "PEAK -51 dBFS", p.text);
    assert(equalArea(frame, reference, 212, 144, 94, 8));
    // The two different measured inclines at the SAME yaw remain separate.
    assert(!equalArea(empty, live, 131, 72, 18, 17));
    assert(!equalArea(empty, live, 131, 136, 18, 17));
    assert(equalArea(empty, live, 132, 106, 13, 15)); // unsupported middle is dark
    assert(!equalArea(empty, live, 213, 118, 92, 25)); // actual burst FFT
    s.cells[2] = {50, 570, -34, 3, 40};
    s.cellCount = 3;
    views.renderRaw(c, s);
    assert(!equalArea(live, frame, 111, 75, 9, 7));
    s.cells[2].ageDs = 1040;
    const Frame freshCell = frame;
    views.renderRaw(c, s);
    assert(!equalArea(freshCell, frame, 101, 69, 20, 17));
    s.poseFresh = false;
    views.renderRaw(c, s);
    assert(equalArea(empty, frame, 8, 51, 191, 125));
    assert(equalArea(live, frame, 213, 118, 92, 25));
    s.fresh = false; s.ageMs = 3200;
    views.renderRaw(c, s);
    assert(!equalArea(live, frame, 211, 54, 94, 46));
    assert(!equalArea(live, frame, 213, 118, 92, 25)); // old FFT retained with distinct ink
    // rawModes follows the ways out of this page.
    assert(views.touchRaw(115, 221) == RawAction::None && views.active());
    assert(frame.front() == 0xBEEF && frame.back() == 0xBEEF);
}

void fanPalette(bool daylight, bool raw) {
    SignalViews views;
    Frame frame{};
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    const auto& p = c.palette();
    signal::RawSnapshot burst;
    signal::Snapshot ap;
    auto list = targets();
    if (raw) views.openRaw();
    else {
        views.open();
        views.render(c, ap, list);
        SignalViews::Bssid chosen;
        assert(views.touch(15, 60, chosen));
        views.selectionResult(true);
    }
    auto render = [&] {
        if (raw) views.renderRaw(c, burst);
        else views.render(c, ap, list);
    };
    auto& plot = raw ? static_cast<signal::DirectionPlot&>(burst) : static_cast<signal::DirectionPlot&>(ap);
    plot.poseFresh = true;
    plot.pose = {true, 1, 0, 0, 5000};
    render();
    assert(c.readPixel(103, 142) == p.accent); // expanding ping at t=200 ms
    assert(c.readPixel(103, 124) == p.edge && c.readPixel(103, 125) == p.background); // dotted spoke
    for (int y = 51; y < 176; ++y) for (int x = 8; x < 199; ++x) {
        const auto color = c.readPixel(x, y);
        assert(color == p.background || color == p.edge || color == p.accent || color == p.secondary);
    }
    const auto ping = frame;
    plot.pose.ms += 400;
    render();
    assert(!equalArea(frame, ping, 25, 76, 180, 80));
    views.setReducedMotion(true); render();
    assert(c.readPixel(103, 68) == p.accent); // fixed outer dotted bow
    const auto still = frame;
    plot.pose.ms += 400; render();
    assert(equalArea(frame, still, 8, 51, 191, 125));
    plot.sectors[0] = {1, raw ? -30 : -45, 0, 0, 0};
    plot.sampleCount = 1;
    render();
    assert(c.readPixel(103, 104) == p.accent && c.readPixel(104, 105) == p.accent);
    // One real reading earns a leader and an inverse tag. The tag ends the scope's title
    // row, three columns short of the frame as it is three rows below it.
    assert(c.readPixel(192, 55) == p.accent && c.readPixel(194, 64) == p.accent);
    assert(c.readPixel(195, 60) == p.background && c.readPixel(192, 54) == p.background);
    assert(c.readPixel(192, 65) == p.background);
    assert(c.readPixel(12, 66) == p.background); // and nothing stands in the fan's top band
    assert(c.readPixel(100, 101) != p.accent); // a single reading cannot earn the boxed cross
    // Dead ahead reads 0, without the sign a bearing to either side carries: the tag is a
    // cell shorter, and the title's dotted rule stops three columns before it.
    const int beforeTag = raw ? 102 : 108;
    assert(c.readPixel(beforeTag, 55) != p.accent && c.readPixel(beforeTag + 3, 55) == p.accent);
    for (int x = beforeTag; x < beforeTag + 3; ++x) assert(c.readPixel(x, 57) == p.background);
    plot.sectors[0].yawDeg = 6; render();
    assert(c.readPixel(beforeTag, 55) == p.accent);
    plot.sectors[0].yawDeg = 0; render();
    lockOn(plot, 0); render();
    assert(c.readPixel(192, 55) == p.accent);  // inverse label
    assert(c.readPixel(100, 101) == p.accent); // qualified square
    assert(c.readPixel(103, 104) == p.text);
    assert(!equalArea(frame, still, 80, 78, 33, 15)); // leader joins label to measured orientation
    unlock(plot);
    plot.sectors[0].ageMs = (raw ? signal::RawFreshMs : signal::SignalFreshMs) + 1;
    render();
    assert(c.readPixel(103, 104) == p.muted); // retained observation shrinks to one pixel
    assert(c.readPixel(104, 105) == p.background);
    assert(c.readPixel(192, 55) == p.background); // stale-only unqualified observation loses its tag
    assert(c.readPixel(193, 57) == p.edge);       // and the dotted rule runs the whole row again

    // A faint network dead ahead plots at the rim, under the band the tag used to stand in,
    // where the aged lock was drawn through its own tag. The tag is whole in the title row,
    // and so is the lock beneath it.
    {
        const auto kept = plot.sectors[0];
        const auto aged = uint32_t((raw ? signal::RawFreshMs : signal::SignalFreshMs) + 1);
        plot.sectors[0] = {3, raw ? -80 : -85, 0, 0, aged};
        lockOn(plot, 0);
        render();
        const auto tagWhole = [&] {
            for (int y = 55; y < 65; ++y) for (int x = 100; x < 195; ++x)
                if (c.readPixel(x, y) != p.accent && c.readPixel(x, y) != p.onAccent) return false;
            return true;
        };
        assert(tagWhole());
        int lockY = raw ? 73 : 74;
        assert(c.readPixel(100, lockY - 3) == p.muted && c.readPixel(106, lockY + 3) == p.muted);
        assert(c.readPixel(103, lockY) == p.muted && c.readPixel(103, lockY - 6) == p.muted);
        assert(c.readPixel(103, 65) == p.accent); // the leader comes straight down to it
        // At the floor of the scale the lock stands on the rim itself, and the upper arm of
        // its cross reaches the title row. The tag is drawn over it, not the arm over the tag.
        plot.sectors[0].peakDb = raw ? -90 : -95;
        lockOn(plot, 0);
        render();
        lockY = 68;
        assert(tagWhole());
        assert(c.readPixel(100, lockY - 3) == p.muted && c.readPixel(106, lockY + 3) == p.muted && c.readPixel(103, lockY) == p.muted);
        // Nothing is lettered in the band of the fan it used to cover.
        for (int y = 66; y < 76; ++y) {
            assert(c.readPixel(12, y) == p.background && c.readPixel(13, y) == p.background);
            for (int x = 12; x < 195; ++x) assert(c.readPixel(x, y) != p.onAccent);
        }
        plot.sectors[0] = kept;
        unlock(plot);
        render();
    }

    // The resting receiver has dozens of readings in one sector. An older
    // stronger sample must not silence a weaker, freshly pose-tagged return.
    plot.sampleCount = 52;
    plot.occupiedSectors = 1;
    burst.hasBurst = burst.fresh = true;
    burst.centerMHz = 2417; burst.rateMHz = 20; burst.ageMs = 105;
    burst.acDbfs = -50; burst.peakDbfs = -61;
    ap.hasTarget = true; ap.target = list.rows[0]; ap.targetAgeMs = 105;
    ap.target.rssi = -65;
    auto& sector = plot.sectors[0];
    sector.count = 52;
    sector.latestDb = raw ? -50 : -65;
    sector.latestYawDeg = 12;
    sector.latestAgeMs = 105;
    const auto olderPeak = sector;
    render();
    const Frame live = frame;
    const int liveY = raw ? 92 : 89;
    assert(c.readPixel(118, liveY) == p.accent);
    assert(c.readPixel(116, liveY - 2) == p.accent); // sector support gets the small box
    assert(c.readPixel(192, 55) == p.accent);
    sector.peakDb = sector.latestDb;
    sector.yawDeg = sector.latestYawDeg;
    sector.ageMs = sector.latestAgeMs;
    render();
    assert(frame == live); // entire tag, leader and marker equal that actual weaker sample

    // A bearing is renewed by every reading that bears on it, so one that is old has had
    // none. Its mark is muted, the tag is its own and says so, and a return drawn beside
    // it keeps its own mark and takes no tag.
    sector = olderPeak;
    lockOn(plot, 0);
    render();
    const Frame held = frame;
    assert(!equalArea(held, live, 56, 55, 139, 10)); // the tag reads the bearing now, marked old
    assert(c.readPixel(118, liveY) == p.accent);     // the return's mark
    assert(c.readPixel(100, 101) == p.muted && c.readPixel(103, 104) == p.muted); // the lock
    assert(equalArea(held, live, 13, 67, 48, 8));    // and nothing is lettered under the title
    sector.latestAgeMs = UINT32_MAX;
    render();
    assert(equalArea(frame, held, 56, 55, 139, 10)); // the same tag with no live return at all
    // Renewed, the lock is drawn in the accent and its tag is a cell shorter by the word.
    lockAt(plot, 0, olderPeak.peakDb);
    render();
    assert(c.readPixel(100, 101) == p.accent && c.readPixel(103, 104) == p.text);
    assert(!equalArea(frame, held, 56, 55, 139, 10));
    unlock(plot);
    sector = olderPeak;
    sector.ageMs = 240;
    render();
    const Frame freshPeak = frame;
    sector.latestAgeMs = UINT32_MAX;
    render();
    assert(frame == freshPeak); // still-fresh peak consistently represents its sector
}
}

// The field and the fan take their heat from the Spectrum instrument's level key, in
// square blocks six pixels across. The instrument's own key is read off its screen here,
// so the two cannot drift apart.
void spectrumHeat(bool daylight) {
    static Frame frame;
    frame = {};
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    const auto& p = c.palette();
    SpectrumUi instrument;
    instrument.render(c);
    std::array<uint16_t, 16> key{};
    for (int row = 0; row < 32; ++row) key[(31 - row) * 15 / 31] = c.readPixel(302, 114 + row);
    assert(key[0] == p.panel && key[15] != key[0] && key[5] != key[10]);

    SignalViews views;
    SignalViews::Bssid chosen{};
    signal::Snapshot s;
    auto list = targets();
    views.open();
    views.render(c, s, list);
    assert(views.touch(15, 60, chosen));
    views.selectionResult(true);
    s.hasTarget = true;
    s.target = list.rows[0];
    s.poseFresh = true;
    s.pose = {true, 1, 0, 20, 0};
    const auto keyStrip = [&] {
        for (int step = 1; step <= 15; ++step)
            if (c.readPixel(253 + (step - 1) * 3, 196) != key[step]) return false;
        return true;
    };
    views.render(c, s, list);
    assert(keyStrip()); // RAD: the caption row carries the fifteen steps above the floor

    // One reading dead ahead at -45 dBm stands 56 px up the fan, on step 10.
    s.cellCount = 1;
    s.cells[0] = {0, 200, -45, 1, 0};
    s.sampleCount = 1;
    views.render(c, s, list);
    for (int y = 100; y < 106; ++y) for (int x = 99; x < 105; ++x)
        assert(x == 103 || c.readPixel(x, y) == key[10]); // one whole block; the spoke runs up x=103
    assert(c.readPixel(112, 101) == key[7]);        // two blocks out, three steps cooler
    assert(c.readPixel(124, 101) == p.background);  // beyond its reach
    // At 30 seconds its reach has drawn in by two pixels of twenty and still covers that block.
    s.cells[0].ageDs = 300;
    views.render(c, s, list);
    assert(c.readPixel(100, 101) == key[10] && c.readPixel(112, 101) != p.background);
    // The same reading 104 seconds old keeps its color and has drawn in.
    s.cells[0].ageDs = 1040;
    views.render(c, s, list);
    assert(c.readPixel(100, 101) == key[10] && c.readPixel(112, 101) == p.background);
    // Heat stays inside the fan: the strongest level sits at the origin and none falls below it.
    s.cells[0] = {0, 200, -20, 1, 0};
    views.render(c, s, list);
    assert(c.readPixel(100, 150) == key[14] && c.readPixel(100, 162) == p.background);

    // THRU plots the same reading at the center of view, in the same block and step.
    s.cells[0] = {0, 200, -45, 1, 0};
    views.touch(200, 220, chosen);
    views.render(c, s, list);
    assert(keyStrip());
    assert(c.readPixel(100, 116) == key[10] && c.readPixel(101, 117) == key[10]);
    assert(c.readPixel(150, 70) == p.background); // an unsampled direction keeps the page color

    // A weak reading five degrees to the right stands eight pixels away. The blocks it was
    // measured in show its own step 3, though they lie well inside the reach of step 10.
    s.cellCount = 2;
    s.cells[1] = {50, 200, -80, 1, 0};
    views.render(c, s, list);
    assert(c.readPixel(100, 116) == key[10]);
    assert(c.readPixel(106, 116) == key[3] && c.readPixel(112, 116) == key[3]);
    assert(c.readPixel(94, 116) == key[9]); // on its other side the strong reading cools as before
    // Order does not matter: the hotter of two readings measured in one block keeps it.
    std::swap(s.cells[0], s.cells[1]);
    const Frame swapped = frame;
    views.render(c, s, list);
    assert(swapped == frame);
    s.cells[0] = {0, 200, -45, 1, 0};
    s.cells[1] = {5, 200, -80, 1, 0}; // Half a degree off, and drawn last.
    views.render(c, s, list);
    assert(c.readPixel(100, 116) == key[10]);

    // A reading in every five-degree cell fills the view to its frame, even when every one
    // of them is the weakest and the oldest the field keeps. Only the title's plate and the
    // center mark stand on the page color.
    s.pose = {true, 1, 0, 45, 0};
    s.cellCount = 0;
    for (int yaw = -60; yaw <= 60; yaw += 5)
        for (int incline = 0; incline <= 90; incline += 5)
            s.cells[s.cellCount++] = {int16_t((yaw + 360) % 360 * 10), int16_t(incline * 10), -95, 1, 1199};
    // The rest of the field lies behind the unit and above the view. None of it is drawn.
    for (int yaw = 65; yaw <= 295; yaw += 5)
        s.cells[s.cellCount++] = {int16_t(yaw * 10), 450, -20, 1, 0};
    views.render(c, s, list);
    unsigned blocks = 0;
    for (int y = 52; y < 175; y += 6) for (int x = 9; x < 198; x += 6) {
        const bool plate = x < 65 && y < 66, mark = x > 92 && x < 112 && y > 102 && y < 122;
        if (plate || mark) continue;
        assert(c.readPixel(x, y) == key[1]);
        ++blocks;
    }
    assert(blocks > 600);
    // Looked at from flat, the same field is the fan: every block the wedge admits is raised.
    views.touch(280, 220, chosen);
    s.pose = {true, 1, 0, 20, 0};
    s.cellCount = 0;
    for (int yaw = -70; yaw <= 70; yaw += 5)
        for (int db = -95; db <= -20; db += 5)
            s.cells[s.cellCount++] = {int16_t((yaw + 360) % 360 * 10), 200, int8_t(db), 1, 0};
    views.render(c, s, list);
    assert(c.readPixel(100, 70) != p.background && c.readPixel(40, 130) != p.background &&
           c.readPixel(160, 130) != p.background && c.readPixel(100, 150) != p.background);
    views.touch(200, 220, chosen);
}

// Every label in the plot rail is drawn at rail size, so its ink reaches the two rows
// that only double-size glyphs occupy. A cell's first column is where its tap begins.
void plotRail(bool daylight) {
    Frame frame{};
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    const auto viewHint = [&](int center, const char* status, const char* action) {
        Frame expected{};
        Canvas ref(expected.data() + 1);
        const auto& p = c.palette();
        ref.fillRect(0, 0, 160, 17, p.panel);
        ref.text(8, 5, status, p.secondary);
        assert(equalArea(frame, expected, 0, 0, 160, 17));
        const char* plot = center == 267 ? "RAD" : "THRU";
        ref.fillRect(center - 40, 209, 80, 26, p.accent);
        theme::drawLabel(ref, center == 267 ? 250 : 138, 209, plot, p.onAccent);
        ref.text(center - int(std::strlen(action)) * 3, 227, action, p.onAccent);
        assert(equalArea(frame, expected, center - 40, 209, 80, 26));
    };
    const auto large = [&](int x0, int x1) {
        for (int x = x0; x < x1; ++x)
            for (int y = 216; y < 218; ++y)
                if (c.readPixel(x, y) != c.palette().panel) return true;
        return false;
    };
    SignalViews views;
    SignalViews::Bssid chosen{};
    signal::Snapshot s;
    auto list = targets();
    const auto pick = [&] {
        views.render(c, s, list);
        assert(views.touch(15, 60, chosen));
        views.selectionResult(true);
        views.render(c, s, list);
    };
    views.open();
    views.render(c, s, list);
    // The list's rail is its two page turns. NEXT is lettered at rail size.
    assert(large(220, 260));
    // PREV is greyed on the first page: a broken-edged tab in the left half, three columns in.
    assert(c.readPixel(150, 222) == c.palette().background && c.readPixel(165, 222) == c.palette().panel);
    pick();
    // Three cells for Vision's own pages. Columns well inside a cell: a divider or a
    // neighbour's label is not counted.
    assert(large(18, 90) && large(140, 180)); // TARGETS and THRU
    assert(c.readPixel(230, 222) == c.palette().accent); // RAD is on show
    viewHint(267, "VISION / AUTO TILT", "TAP TO HOLD");
    views.touch(106, 220, chosen);
    assert(views.wantsTargets());
    pick();
    views.touch(107, 220, chosen); // THRU's first column
    assert(views.active() && !views.wantsTargets());
    views.render(c, s, list);
    assert(c.readPixel(120, 222) == c.palette().accent && c.readPixel(230, 222) == c.palette().panel);
    viewHint(160, "VISION / MANUAL VIEW", "TAP FOR AUTO");
    views.touch(213, 220, chosen); // its last: the same tab again hands the choice back to the tilt
    views.render(c, s, list);
    viewHint(160, "VISION / AUTO TILT", "TAP TO HOLD");
    views.touch(214, 220, chosen); // RAD's first
    views.render(c, s, list);
    assert(c.readPixel(120, 222) == c.palette().panel && c.readPixel(230, 222) == c.palette().accent);
    // No cell of either rail leaves Vision.
    for (int x : {0, 30, 63, 64, 106}) {
        views.touch(x, 220, chosen);
        assert(views.wantsTargets());
        pick();
    }

    signal::RawSnapshot burst;
    burst.centerMHz = 2437; burst.rateMHz = 20;
    views.openRaw();
    views.renderRaw(c, burst);
    assert(large(18, 90) && large(140, 180)); // The instrument image's plot has the same rail.
    viewHint(267, "VISION / AUTO TILT", "TAP TO HOLD");
    assert(views.touchRaw(106, 220) == RawAction::Targets && views.wantsTargets());
    assert(views.touchRaw(106, 220) == RawAction::Plot && !views.wantsTargets());
    assert(views.touchRaw(107, 220) == RawAction::None && views.active());
    views.renderRaw(c, burst);
    viewHint(160, "VISION / MANUAL VIEW", "TAP FOR AUTO");
    assert(views.touchRaw(0, 239) == RawAction::Targets && views.touchRaw(0, 239) == RawAction::Plot);
    assert(views.touchRaw(319, 204) == RawAction::None);
    views.renderRaw(c, burst);
    viewHint(267, "VISION / MANUAL VIEW", "TAP FOR AUTO");
}

// A sweep is read back against the live pose. Without one its totals are unknown, which the
// panels show apart from a counted zero. A reading that was never taken is not an old one.
void unknownSweep(bool daylight) {
    Frame frame{};
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    SignalViews views;
    SignalViews::Bssid chosen{};
    signal::Snapshot s;
    auto list = targets();
    views.open();
    views.render(c, s, list);
    assert(views.touch(15, 60, chosen));
    views.selectionResult(true);
    s.hasTarget = true;
    s.target = list.rows[0];
    s.poseFresh = true;
    s.pose = {true, 1, 0, 20, 0};
    views.render(c, s, list);
    const Frame counted = frame; // RAD with a live pose and no readings: 0, 0/12, 0 DEG
    s.poseFresh = false;
    views.render(c, s, list);
    const Frame unknown = frame;
    {
        // With a pose the apex of the fan is a caret over the point the spokes leave from.
        // Without one it asks. The question mark is as tall as a line of text, so it stands
        // on a plate of the page color, clear of the spokes and of the readout row beneath.
        const auto& p = c.palette();
        assert(counted[1 + 159 * Width + 103] == p.accent && counted[1 + 160 * Width + 103] == p.edge);
        Frame marked = counted;
        Canvas reference(marked.data() + 1);
        reference.setDaylight(daylight);
        reference.fillRect(99, 153, 9, 10, p.background);
        reference.text(101, 155, "?", p.accent);
        assert(equalArea(marked, unknown, 90, 140, 30, 26));
        assert(c.readPixel(103, 155) == p.accent && c.readPixel(103, 161) == p.accent);
        for (int y = 162; y < 166; ++y) for (int x = 60; x < 150; ++x) assert(c.readPixel(x, y) == p.background);
        assert(c.readPixel(103, 152) == p.edge); // the middle spoke goes on above the plate
    }
    assert(!equalArea(counted, unknown, 12, 166, 48, 8));  // READS
    assert(!equalArea(counted, unknown, 213, 148, 92, 22)); // SECTORS and ARC
    s.sampleCount = 7; s.occupiedSectors = 3; s.coverageDeg = s.bearing.arcDeg = 90;
    views.render(c, s, list); // totals left over from an earlier pose are not shown either
    assert(equalArea(unknown, frame, 12, 166, 180, 8) && equalArea(unknown, frame, 213, 148, 92, 22));

    s.sampleCount = s.occupiedSectors = s.coverageDeg = s.bearing.arcDeg = 0;
    s.poseFresh = true;
    views.touch(200, 220, chosen); // THRU
    views.render(c, s, list);
    const Frame fresh = frame;
    s.poseFresh = false;
    views.render(c, s, list);
    assert(!equalArea(fresh, frame, 213, 148, 92, 22)); // SECTORS and ARC
    s.targetAgeMs = signal::SignalFreshMs + 1;
    views.render(c, s, list);
    assert(!equalArea(fresh, frame, 213, 56, 92, 8)); // LAST RX / OLD
    s.hasTarget = false;
    s.targetAgeMs = 0;
    views.render(c, s, list);
    assert(equalArea(fresh, frame, 213, 56, 92, 8)); // no network picked: plain LAST RX

    signal::RawSnapshot raw;
    raw.centerMHz = 2437; raw.rateMHz = 20;
    raw.poseFresh = true;
    raw.pose = {true, 1, 0, 60, 0};
    SignalViews burst;
    burst.openRaw();
    burst.touchRaw(200, 220); // THRU
    burst.renderRaw(c, raw);
    const Frame rawCounted = frame;
    raw.poseFresh = false;
    burst.renderRaw(c, raw);
    assert(!equalArea(rawCounted, frame, 212, 144, 94, 30));
}

// A silence reads in seconds to 99, then in minutes to 99, then in hours. A picked network
// is kept however long it has been silent, and counted in seconds alone its line ran past
// the edge of the panel beside the plot.
void silences(bool daylight) {
    static Frame frame;
    frame = {};
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    const auto& p = c.palette();
    // The line as it should read on its panel, with nothing lettered after it up to `until`.
    const auto reads = [&](int x, int y, const char* text, int until) {
        std::array<uint16_t, Width * 8> line;
        line.fill(p.panel);
        Canvas expected(line.data(), Width, 8);
        expected.text(0, 0, text, p.secondary);
        for (int row = 0; row < 8; ++row)
            for (int px = x; px < until; ++px)
                if (c.readPixel(px, y + row) != line[row * Width + px - x]) return false;
        return true;
    };
    const struct { uint64_t ms; const char* text; } steps[] = {
        {0, "0s AGO"}, {99999, "99s AGO"}, {100000, "1m AGO"}, {5999999, "99m AGO"}, {6000000, "1h AGO"},
        {99999000, "27h AGO"}, {UINT64_MAX, "999h AGO"},
    };
    auto list = targets();
    list.rows[0].channel = 165;
    {
        // A row of the list: the age ends where the level above it ends.
        SignalViews views;
        signal::Snapshot s;
        views.open();
        for (const auto& step : steps) {
            list.agesMs[0] = step.ms;
            views.render(c, s, list);
            const int x = 288 - int(std::strlen(step.text)) * 6;
            assert(reads(x, 68, step.text, 288) && reads(x - 18, 68, "", x));
        }
        // The panel beside a plot drawn here: channel, two spaces and the silence.
        SignalViews::Bssid chosen{};
        assert(views.touch(15, 60, chosen));
        views.selectionResult(true);
        s.hasTarget = true;
        s.target = list.rows[0];
        for (const auto& step : steps) {
            s.targetAgeMs = step.ms;
            views.render(c, s, list);
            char line[32];
            std::snprintf(line, sizeof(line), "CH165  %s", step.text);
            assert(reads(213, 87, line, 312));
            for (int y = 87; y < 95; ++y) for (int x = 312; x < Width; ++x) assert(c.readPixel(x, y) == p.background);
        }
    }
    static signal::RawSnapshot raw;
    static signal::BeaconSnapshot net;
    raw = {};
    net = {};
    raw.centerMHz = 5825; raw.rateMHz = 20;
    raw.hasBurst = true;
    SignalViews views;
    views.openRaw();
    // A burst alone: milliseconds under a second, then the same steps.
    raw.ageMs = 999;
    views.renderRaw(c, raw);
    assert(reads(212, 87, "999ms AGO", 306));
    for (const auto& step : steps) {
        if (step.ms < 1000) continue;
        raw.ageMs = step.ms;
        views.renderRaw(c, raw);
        assert(reads(212, 87, step.text, 306));
    }
    // A watched network gone quiet: channel, one space and the silence.
    net.watching = net.heard = true;
    net.network = list.rows[0];
    net.levelDbm = -70;
    for (const auto& step : steps) {
        net.ageMs = step.ms;
        views.renderRaw(c, raw, nullptr, &net);
        char line[32];
        std::snprintf(line, sizeof(line), "CH165 %s", step.text);
        assert(reads(213, 85, line, 312));
    }
}

// The Spectrum image's one Vision: the picked network's beacons and the raw power of its
// channel, measured in the same sweep and shown on one page. One of them is plotted, the
// other keeps its lock on the plot as an open box, and the panel reads both.
void bothReadings(bool daylight) {
    static Frame frame;
    frame = {};
    frame.front() = frame.back() = 0xBEEF;
    Canvas c(frame.data() + 1);
    c.setDaylight(daylight);
    const auto& p = c.palette();
    SignalViews views;
    views.openRaw();
    views.touchRaw(280, 220); // hold RAD
    static signal::RawSnapshot raw;
    static signal::BeaconSnapshot net;
    raw = {};
    net = {};
    raw.centerMHz = 5220; raw.rateMHz = 20;
    raw.poseFresh = net.poseFresh = true;
    raw.pose = net.pose = {true, 1, 0, 20, 100};

    // Without a watched network the page is raw I/Q alone, as it was, and a tap where the
    // button would be changes nothing.
    views.renderRaw(c, raw);
    const Frame alone = frame;
    views.renderRaw(c, raw, nullptr, &net);
    assert(frame == alone);
    views.touchRaw(250, 30);

    net.watching = true;
    net.network = targets().rows[2];
    views.renderRaw(c, raw, nullptr, &net);
    const Frame waiting = frame;
    assert(!equalArea(alone, waiting, 80, 20, 232, 28));   // the network's name, its address and the button
    assert(!equalArea(alone, waiting, 206, 51, 106, 125)); // two readings in the panel
    assert(equalArea(alone, waiting, 0, 204, 320, 36));    // the same rail
    // The network is plotted first, and the bar stands beside its reading.
    assert(c.readPixel(208, 70) == p.accent && c.readPixel(208, 115) == p.panel);
    views.touchRaw(250, 30);
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 70) == p.panel && c.readPixel(208, 115) == p.accent);
    assert(!equalArea(waiting, frame, 186, 20, 82, 27));  // the button names the reading a tap would plot
    assert(equalArea(waiting, frame, 268, 18, 52, 31));   // beside the mode key, which stays as it was
    assert(!equalArea(waiting, frame, 12, 55, 60, 9));    // and the scope names the one that is
    assert(!equalArea(waiting, frame, 8, 180, 304, 8));   // each reading has its own caption
    views.touchRaw(185, 30); // beside the button
    views.touchRaw(268, 30); // between it and the mode key
    views.touchRaw(250, 48); // below it
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 115) == p.accent);
    views.touchRaw(267, 46); // its last corner
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 70) == p.accent);
    views.touchRaw(186, 20); // its first corner
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 115) == p.accent);
    views.touchRaw(186, 20);
    views.renderRaw(c, raw, nullptr, &net);
    assert(frame == waiting);

    // Each reading has its own field, and the plot draws the heat of the one it plots. The
    // network's stands dead ahead and the raw one 45 degrees to the right, both 56 px out.
    net.heard = net.fresh = true;
    net.levelDbm = -52; net.perSecond = 10;
    net.cellCount = 1;
    net.cells[0] = {0, 200, -45, 1, 0};
    net.sampleCount = 1; net.occupiedSectors = 3; net.coverageDeg = net.bearing.arcDeg = 80;
    raw.hasBurst = raw.fresh = true;
    raw.acDbfs = -60; raw.gainIndex = 41;
    raw.cellCount = 1;
    raw.cells[0] = {450, 200, -30, 1, 0};
    raw.sampleCount = 1; raw.occupiedSectors = 5; raw.coverageDeg = raw.bearing.arcDeg = 140;
    views.renderRaw(c, raw, nullptr, &net);
    const Frame network = frame;
    assert(c.readPixel(100, 101) != p.background && c.readPixel(144, 121) == p.background);
    assert(!equalArea(waiting, network, 213, 56, 92, 37));  // a level, and the beacons a second behind it
    assert(!equalArea(waiting, network, 213, 102, 92, 37)); // the burst's power and its gain
    assert(!equalArea(waiting, network, 8, 180, 304, 8));   // no longer waiting for a beacon
    views.touchRaw(250, 30);
    views.renderRaw(c, raw, nullptr, &net);
    const Frame power = frame;
    assert(c.readPixel(100, 101) == p.background && c.readPixel(144, 121) != p.background);
    assert(equalArea(network, power, 213, 56, 92, 37) && equalArea(network, power, 213, 102, 92, 37));
    // The sweep totals under the readings are those of the reading that is plotted.
    assert(!equalArea(network, power, 213, 148, 92, 24));
    raw.occupiedSectors = 3; raw.coverageDeg = raw.bearing.arcDeg = 80;
    views.renderRaw(c, raw, nullptr, &net);
    assert(equalArea(network, frame, 213, 148, 92, 24));
    raw.occupiedSectors = 5; raw.coverageDeg = raw.bearing.arcDeg = 140;
    views.touchRaw(250, 30);

    // A network that has gone quiet keeps its last level, in muted ink and marked old.
    net.fresh = false; net.ageMs = 4000;
    views.renderRaw(c, raw, nullptr, &net);
    assert(!equalArea(network, frame, 213, 56, 92, 8) && !equalArea(network, frame, 213, 66, 92, 16));
    assert(!equalArea(network, frame, 213, 85, 92, 8) && !equalArea(network, frame, 8, 180, 304, 8));
    assert(equalArea(network, frame, 213, 102, 92, 37)); // the raw reading is as live as it was
    static Frame quiet;
    quiet = frame;
    net.heard = false;
    views.renderRaw(c, raw, nullptr, &net);
    assert(!equalArea(quiet, frame, 8, 180, 304, 8)); // never heard here is not the same as gone quiet
    assert(equalArea(waiting, frame, 213, 66, 92, 16)); // and shows no level, whatever the snapshot holds
    net.heard = net.fresh = true; net.ageMs = 0;

    // A return is fresh for the second a beacon is. Older, it shrinks to one muted pixel.
    net.sectors[0] = {4, -45, 0.f, 20.f, 150};
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(103, 104) == p.accent && c.readPixel(104, 105) == p.accent);
    net.sectors[0].ageMs = signal::BeaconFreshMs + 1;
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(103, 104) == p.muted && c.readPixel(104, 105) == p.background);
    net.sectors[0] = {};

    // The reading that is not plotted keeps its lock on the plot: an open box in secondary
    // ink on the page color, with that reading's tag beside it.
    raw.sectors[1] = {4, -30, 45.f, 20.f, 150};
    lockOn(raw, 1);
    views.renderRaw(c, raw, nullptr, &net);
    const Frame boxed = frame;
    assert(c.readPixel(140, 117) == p.secondary && c.readPixel(146, 123) == p.secondary);
    assert(c.readPixel(143, 120) == p.background && c.readPixel(139, 116) == p.background);
    assert(!equalArea(network, boxed, 148, 115, 15, 11)); // its tag
    assert(equalArea(network, boxed, 8, 180, 304, 8));    // one lock on the plot needs no key
    // With the plotted reading locked as well, the caption says which mark is whose.
    net.sectors[0] = {4, -45, 0.f, 20.f, 150};
    lockOn(net, 0);
    views.renderRaw(c, raw, nullptr, &net);
    const Frame twoLocks = frame;
    assert(c.readPixel(100, 101) == p.accent && c.readPixel(103, 104) == p.text); // the boxed cross
    assert(c.readPixel(140, 117) == p.secondary);
    assert(!equalArea(boxed, twoLocks, 8, 180, 304, 8));
    // The caption names only a box that is on the plot. One outside the fan is not drawn.
    raw.sectors[1].yawDeg = 100;
    lockOn(raw, 1);
    views.renderRaw(c, raw, nullptr, &net);
    assert(equalArea(network, frame, 139, 115, 26, 11) && !equalArea(twoLocks, frame, 8, 180, 304, 8));
    // Plotting the raw reading swaps the marks: its lock is the cross and the network's the box.
    raw.sectors[1].yawDeg = 45;
    lockOn(raw, 1);
    views.touchRaw(250, 30);
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(140, 117) == p.accent && c.readPixel(143, 120) == p.text);
    assert(c.readPixel(100, 101) == p.secondary && c.readPixel(103, 104) == p.background);
    assert(!equalArea(twoLocks, frame, 8, 180, 304, 8));
    // A lock that was withdrawn leaves no box, whatever sector it last named.
    net.locked = false;
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(100, 101) == p.background);
    net.locked = true;
    views.touchRaw(250, 30);

    // THRU titles the field for its reading and draws the same two marks.
    views.touchRaw(200, 220);
    raw.sectors[1].yawDeg = 20;
    lockOn(raw, 1);
    views.renderRaw(c, raw, nullptr, &net);
    const Frame field = frame;
    assert(c.readPixel(100, 116) != p.background && c.readPixel(190, 113) == p.background);
    assert(c.readPixel(135, 110) == p.secondary && c.readPixel(138, 113) == p.background);
    views.touchRaw(250, 30);
    views.renderRaw(c, raw, nullptr, &net);
    assert(!equalArea(field, frame, 9, 52, 90, 12));
    assert(c.readPixel(190, 113) != p.background && c.readPixel(100, 110) == p.secondary);
    // A box whose place is outside the frame is left out, tag and all.
    views.touchRaw(250, 30);
    raw.sectors[1].yawDeg = 45;
    lockOn(raw, 1);
    views.renderRaw(c, raw, nullptr, &net);
    assert(equalArea(field, frame, 160, 100, 38, 30) && !equalArea(field, frame, 8, 180, 304, 8));
    // Near the right edge of the frame the tag stands to the left of its box.
    raw.sectors[1].yawDeg = 40;
    lockOn(raw, 1);
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(180, 110) == p.secondary && c.readPixel(183, 113) == p.background);
    assert(!equalArea(field, frame, 164, 108, 15, 11) && equalArea(field, frame, 188, 100, 10, 30));

    // Opening the page again plots the network.
    views.touchRaw(250, 30);
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 115) == p.accent);
    views.openRaw();
    views.renderRaw(c, raw, nullptr, &net);
    assert(c.readPixel(208, 70) == p.accent);
    assert(frame.front() == 0xBEEF && frame.back() == 0xBEEF);
}

// The bearing is fitted to every reading of the sweep. The plots show how far to either
// side it may be out, and the caption says where it is when it is not on the plot.
void fittedBearing(bool daylight) {
    Frame frame{}, expected{};
    frame.front() = frame.back() = 0xBEEF;
    Canvas c(frame.data() + 1), reference(expected.data() + 1);
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    SignalViews views;
    signal::RawSnapshot raw;
    raw.centerMHz = 5220; raw.rateMHz = 20;
    raw.hasBurst = raw.fresh = true;
    raw.acDbfs = -50; raw.peakDbfs = -60;
    raw.poseFresh = true;
    raw.pose = {true, 1, 0, 24, 100};
    raw.sampleCount = 40;
    raw.coverageDeg = 100; // The ring's own arc. The panel reads the fit's.
    raw.sectors[0] = {40, -45, 0.f, 24.f, 150};
    views.openRaw();
    views.setReducedMotion(true);
    views.touchRaw(280, 220); // hold RAD
    const auto captionIs = [&](const char* text) {
        reference.clear();
        reference.text(8, 180, text, p.text);
        return equalArea(frame, expected, 8, 178, 304, 12);
    };

    // RAD. A level of -45 dBFS plots 67 pixels out from the apex at (103, 160). The lock
    // stands at the fitted bearing, and dots along its arc reach as far to either side as
    // the fit's spread: at 20.4 degrees, 23 pixels across and four down.
    lockAt(raw, 0, -45, 24, 0, 0);
    views.renderRaw(c, raw);
    assert(c.readPixel(103, 93) == p.text && c.readPixel(100, 90) == p.accent); // the boxed cross
    assert(c.readPixel(126, 97) == p.background && c.readPixel(80, 97) == p.background);
    assert(captionIs("CROSS = STRONGEST HEADING, FITTED / SPREAD 0 DEG"));
    // It plots at the level the fit expects with the unit turned to the bearing: the mean
    // round the circle and half the swing over it.
    raw.bearing.meanDb = -55; raw.bearing.swingDb = 20;
    views.renderRaw(c, raw);
    assert(c.readPixel(103, 93) == p.text && c.readPixel(100, 90) == p.accent);
    lockAt(raw, 0, -45, 24, 0, 20.4f);
    views.renderRaw(c, raw);
    assert(c.readPixel(126, 97) == p.accent && c.readPixel(80, 97) == p.accent);
    assert(c.readPixel(131, 99) == p.background); // and none further round: 25 degrees
    assert(c.readPixel(103, 93) == p.text && c.readPixel(100, 90) == p.accent); // the mark lies over the middle
    assert(captionIs("CROSS = STRONGEST HEADING, FITTED / SPREAD 20 DEG"));
    // On heat each dot keeps a surround of the page color.
    raw.cellCount = 1;
    raw.cells[0] = {204, 240, -45, 1, 0};
    views.renderRaw(c, raw);
    assert(c.readPixel(126, 97) == p.accent && c.readPixel(129, 97) != p.background);
    assert(c.readPixel(127, 97) == p.background && c.readPixel(126, 96) == p.background);
    raw.cellCount = 0;
    // An old bearing keeps its spread, in the muted ink of its mark.
    lockAt(raw, 0, -45, 24, signal::RawFreshMs + 1, 20.4f);
    views.renderRaw(c, raw);
    assert(c.readPixel(126, 97) == p.muted && c.readPixel(100, 90) == p.muted);
    // The fan's edge cuts the arc short.
    lockAt(raw, 62, -45, 24, 0, 20.4f);
    views.renderRaw(c, raw);
    assert(c.readPixel(162, 129) == p.text);       // the lock, 62 degrees right
    assert(c.readPixel(165, 136) == p.accent);     // the dot at 68.8 degrees
    assert(c.readPixel(168, 143) == p.background); // and none at 75.6, where the next would be
    // Without a pose there is no heading to put a lock at.
    lockAt(raw, 0, -45, 24, 0, 20.4f);
    raw.poseFresh = false;
    views.renderRaw(c, raw);
    assert(c.readPixel(103, 93) == p.background && c.readPixel(100, 90) == p.background);
    assert(c.readPixel(126, 97) == p.background);
    assert(captionIs("HOLD STILL / FIRST ZERO FLAT, SCREEN UP FOR 1 SEC"));
    raw.poseFresh = true;
    // A bearing outside the fan has no mark, and the caption says how far round it lies.
    lockAt(raw, 100, -45, 24, 0, 8);
    views.renderRaw(c, raw);
    assert(captionIs("STRONGEST HEADING 100 DEG RIGHT / TURN TO FACE IT"));
    lockAt(raw, 260, -45, 24, 0, 8);
    views.renderRaw(c, raw);
    assert(captionIs("STRONGEST HEADING 100 DEG LEFT / TURN TO FACE IT"));
    raw.pose.yawDeg = 80; // The heading it is counted from is the live one.
    views.renderRaw(c, raw);
    assert(captionIs("STRONGEST HEADING 180 DEG RIGHT / TURN TO FACE IT"));
    raw.pose.yawDeg = 0;

    // Without a lock the caption says what the sweep still needs: arc, then steadiness.
    unlock(raw);
    raw.bearing.arcDeg = 150;
    views.renderRaw(c, raw);
    assert(captionIs("KEEP TURNING / THE FIT NEEDS 210 DEG OF ARC"));
    // The panel's arc is the one the caption counts: the fit's.
    const auto totalsAre = [&](const char* sectors, const char* arc, uint16_t ink) {
        reference.fillRect(206, 51, 106, 125, p.panel);
        reference.text(213, 155, "SECTORS", p.secondary);
        reference.text(213, 166, "ARC", p.secondary);
        reference.text(305 - 6 * int(std::strlen(sectors)), 155, sectors, ink);
        reference.text(305 - 6 * int(std::strlen(arc)), 166, arc, ink);
        return equalArea(frame, expected, 206, 154, 106, 22);
    };
    assert(totalsAre("0/12", "150 DEG", p.text));
    {
        // So do the panel of the one Vision and the panel beside a plot drawn in Recon.
        signal::BeaconSnapshot net;
        net.watching = net.poseFresh = true;
        net.pose = raw.pose;
        net.network = targets().rows[2];
        net.coverageDeg = 100;
        net.bearing.arcDeg = 160;
        SignalViews both;
        both.openRaw();
        both.renderRaw(c, raw, nullptr, &net);
        assert(totalsAre("0/12", "160 DEG", p.text));
        signal::Snapshot ap;
        auto list = targets();
        SignalViews recon;
        SignalViews::Bssid chosen;
        recon.open();
        recon.render(c, ap, list);
        assert(recon.touch(15, 60, chosen));
        recon.selectionResult(true);
        ap.hasTarget = ap.poseFresh = true;
        ap.target = list.rows[0];
        ap.pose = raw.pose;
        ap.coverageDeg = 100;
        ap.bearing.arcDeg = 170;
        recon.render(c, ap, list);
        assert(totalsAre("0/12", "170 DEG", p.text));
        ap.poseFresh = false;
        recon.render(c, ap, list);
        assert(totalsAre("--/12", "-- DEG", p.muted));
        views.renderRaw(c, raw);
    }
    raw.bearing.arcDeg = 209;
    views.renderRaw(c, raw);
    assert(captionIs("KEEP TURNING / THE FIT NEEDS 210 DEG OF ARC"));
    raw.bearing.arcDeg = 210;
    views.renderRaw(c, raw);
    assert(captionIs("NO STEADY HEADING YET / KEEP SWEEPING"));
    raw.sectors[0].yawDeg = 180; // every reading behind the operator
    views.renderRaw(c, raw);
    assert(captionIs("READINGS OUT OF VIEW / TURN OR CHANGE TILT"));
    raw.sectors[0].yawDeg = 0;
    raw.sampleCount = 0;
    raw.sectors[0] = {};
    views.renderRaw(c, raw);
    assert(captionIs("TURN, OR PAUSE THEN WALK STRAIGHT AHEAD"));
    raw.sampleCount = 40;
    raw.sectors[0] = {40, -45, 0.f, 24.f, 150};

    // THRU. The cross stands at the bearing and the incline of the readings nearest it,
    // with a bar through it to the spread on either side and a tick at each end.
    views.touchRaw(200, 220);
    raw.pose.pitchDeg = 50;
    lockAt(raw, 0, -45, 50, 0, 0);
    views.renderRaw(c, raw);
    assert(c.readPixel(103, 107) == p.text && c.readPixel(109, 113) == p.text); // the cross, alone
    assert(c.readPixel(120, 113) == p.background && c.readPixel(112, 113) == p.background);
    lockAt(raw, 0, -45, 50, 0, 10);
    views.renderRaw(c, raw);
    assert(c.readPixel(112, 113) == p.text && c.readPixel(94, 113) == p.text);   // the bar
    assert(c.readPixel(120, 110) == p.text && c.readPixel(120, 116) == p.text);  // its right tick
    assert(c.readPixel(86, 110) == p.text && c.readPixel(86, 116) == p.text);    // and its left
    assert(c.readPixel(121, 113) == p.background && c.readPixel(120, 109) == p.background);
    assert(c.readPixel(123, 113) == p.background && c.readPixel(103, 107) == p.text);
    assert(captionIs("CROSS = STRONGEST HEADING, FITTED / SPREAD 10 DEG"));
    // On heat the bar keeps a row of the page color above and below it.
    raw.cellCount = 1;
    raw.cells[0] = {80, 500, -45, 1, 0};
    views.renderRaw(c, raw);
    assert(c.readPixel(114, 113) == p.text && c.readPixel(114, 110) != p.background);
    assert(c.readPixel(114, 112) == p.background && c.readPixel(114, 114) == p.background);
    raw.cellCount = 0;
    // The cross stands at the incline its readings were taken at, not at the live one:
    // ten degrees above the view's center is fourteen rows up.
    lockAt(raw, 0, -45, 60, 0, 10);
    views.renderRaw(c, raw);
    assert(c.readPixel(109, 99) == p.text && c.readPixel(120, 96) == p.text);
    assert(c.readPixel(109, 113) == p.muted && c.readPixel(120, 110) == p.background); // the view's own center
    // Without a pose there is nowhere to put it.
    raw.poseFresh = false;
    views.renderRaw(c, raw);
    assert(c.readPixel(109, 99) == p.background && c.readPixel(120, 96) == p.background);
    raw.poseFresh = true;
    // An end beyond the view runs to the frame.
    lockAt(raw, 40, -45, 50, 0, 20);
    views.renderRaw(c, raw);
    assert(c.readPixel(192, 113) == p.text && c.readPixel(196, 113) == p.text && c.readPixel(198, 113) == p.edge);
    // Past the view's own width the bearing has no cross, and the caption points to it.
    lockAt(raw, 46, -45, 50, 0, 10);
    views.renderRaw(c, raw);
    assert(captionIs("STRONGEST HEADING 46 DEG RIGHT / TURN TO FACE IT"));
    assert(c.readPixel(190, 113) == p.background);
    // Within it, a cross that is not on the plot is above the view or below it.
    lockAt(raw, 45, -45, -20, 0, 10);
    views.renderRaw(c, raw);
    assert(captionIs("STRONGEST HEADING IS ABOVE OR BELOW / CHANGE TILT"));
    // At fixed handset attitude a walking lock stays on THRU's center row.
    // Elevation is a signed reading above the horizon, independent of screen tilt.
    lockAt(raw, 0, -45, -32, 0, 13);
    raw.bearing.walking = true;
    for (bool elevation : {false, true}) {
        raw.bearing.hasElevation = elevation;
        views.renderRaw(c, raw);
        assert(c.readPixel(103, 107) == p.text);
        assert(captionIs("WALK / TOWARD STRONGER SIGNAL / SPREAD 13 DEG"));
        reference.fillRect(206, 154, 106, 22, p.panel);
        reference.text(213, 155, "WALK AZ", p.secondary);
        reference.text(275, 155, "0 DEG", p.text);
        reference.text(213, 166, "ELEV", p.secondary);
        reference.text(elevation ? 263 : 293, 166, elevation ? "-32 DEG" : "--", p.text);
        assert(equalArea(frame, expected, 206, 154, 106, 22));
    }
    unlock(raw);
    raw.pose.position = {1, 1, 2, 0};
    views.renderRaw(c, raw);
    assert(captionIs("TURN IN PLACE OR WALK FORWARD THEN SIDESTEP"));
    assert(frame.front() == 0xBEEF && frame.back() == 0xBEEF);
}

// The Spectrum image's Vision leaves by the mode key in its heading row: WARDRIVE restarts
// the unit into the survey, SPECTRUM goes to the trace. The mode key also works on the picker.
void rawModes(bool daylight) {
    Frame frame{}, page{};
    frame.front() = frame.back() = page.front() = page.back() = 0xBEEF;
    Canvas c(frame.data() + 1), under(page.data() + 1);
    c.setDaylight(daylight);
    under.setDaylight(daylight);
    const auto& p = c.palette();
    signal::RawSnapshot raw;
    signal::BeaconSnapshot net;
    raw.centerMHz = 5220; raw.rateMHz = 20;
    raw.poseFresh = net.poseFresh = true;
    raw.pose = net.pose = {true, 1, 0, 20, 100};
    net.watching = true;
    net.network = targets().rows[2];
    std::snprintf(net.network.ssid.data(), net.network.ssid.size(), "COFFEE_AND_POOR_DECISIONS");
    const signal::BeaconSnapshot* const pages[] = {nullptr, &net};
    for (const signal::BeaconSnapshot* network : pages) {
        SignalViews views;
        views.openRaw();
        views.touchRaw(280, 220); // hold RAD
        views.renderRaw(c, raw, nullptr, network);
        const Frame plain = frame;
        // The shared MODE key keeps four clear columns after the source button.
        Frame expected{};
        Canvas reference(expected.data() + 1);
        reference.setDaylight(daylight);
        reference.clear();
        ModeMenu{}.drawKey(reference);
        assert(equalArea(frame, expected, 268, 18, 52, 31));
        if (network) {
            // A long name is cut four columns short of the button, as the address ends.
            reference.clear();
            reference.text(80, 26, "COFFEE_AND_POOR..", p.text);
            reference.text(80, 37, "02:01:02:03:04:02", p.secondary);
            assert(equalArea(frame, expected, 80, 19, 106, 29));
        }
        assert(!views.choosingMode());
        assert(views.touchRaw(KeyX, KeyY) == RawAction::None && views.choosingMode() && views.active());
        views.renderRaw(c, raw, nullptr, network);
        {
            // The frame is the plot as it stands, with the sheet drawn over it.
            page = plain;
            const ModeRow rows[ModeCount] = {{"RESTART INTO THE SURVEY"}, {"PLOTS ONE SIGNAL AS YOU MOVE"},
                                             {"TRACE THE BAND AT 5220 MHz"}, fpvModeRow(false)};
            ModeMenu sheet;
            assert(sheet.touch(KeyX, KeyY, Mode::Vision, rows) == ModeMenu::Pick::Taken);
            sheet.render(under, Mode::Vision, rows);
            assert(frame == page && frame != plain);
            assert(c.readPixel(12, VisionRowY) == p.accent && c.readPixel(12, WardriveRowY) == p.panel);
            assert(c.readPixel(12, SpectrumRowY) == p.panel);
        }
        // Nothing else answers: the button above the sheet, the rail under it, or its gaps.
        for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{250, 30}, {20, 238}, {160, 238}, {300, 238}, {160, 129}, {160, 164}}) {
            assert(views.touchRaw(x, y) == RawAction::None && views.choosingMode() && views.active());
        }
        views.renderRaw(c, raw, nullptr, network);
        assert(equalArea(frame, page, 0, ModeMenu::Top, Width, Height - ModeMenu::Top));
        // The filled row changes nothing and gives the plot back.
        assert(views.touchRaw(ModeRowX, VisionRowY) == RawAction::None && !views.choosingMode() && views.active());
        views.renderRaw(c, raw, nullptr, network);
        assert(frame == plain);
        if (network) assert(c.readPixel(208, 70) != p.panel); // the network is still the one plotted
        views.setFpvInstalled(true);
        views.touchRaw(KeyX, KeyY);
        assert(views.touchRaw(ModeRowX, FpvRowY) == RawAction::Fpv && views.active());
        views.setFpvInstalled(false);
        // So does a second tap on the key.
        views.touchRaw(KeyX, KeyY);
        assert(views.touchRaw(KeyX, KeyY) == RawAction::None && !views.choosingMode());
        // WARDRIVE asks its owner for a restart. The plot stays up, so a restart that
        // fails can say so on it.
        views.touchRaw(KeyX, KeyY);
        assert(views.touchRaw(ModeRowX, WardriveRowY) == RawAction::Recon && views.active() && !views.choosingMode());
        views.renderRaw(c, raw, "WARDRIVE BOOT FAILED", network);
        assert(!equalArea(frame, plain, 8, 178, 304, 12) && equalArea(frame, plain, 0, 204, Width, 36));
        assert(views.touchRaw(20, 221) == RawAction::Targets && views.wantsTargets());
        // SPECTRUM goes to the trace at once.
        views.touchRaw(KeyX, KeyY);
        assert(views.touchRaw(ModeRowX, SpectrumRowY) == RawAction::Spectrum && !views.active() && !views.choosingMode());
        // Opening the page again finds no sheet left up.
        views.openRaw();
        views.touchRaw(KeyX, KeyY);
        assert(views.choosingMode());
        views.openRaw();
        assert(!views.choosingMode());
    }
    // The trace row names the frequency the plot was last drawn at.
    SignalViews views;
    views.openRaw();
    views.touchRaw(KeyX, KeyY);
    raw.centerMHz = 2412;
    views.renderRaw(c, raw);
    {
        Frame expected{};
        Canvas reference(expected.data() + 1);
        reference.setDaylight(daylight);
        reference.fillRect(18, 166 + 22, 200, 8, p.panel);
        reference.text(18, 166 + 22, "TRACE THE BAND AT 2412 MHz", p.secondary);
        assert(equalArea(frame, expected, 18, 166 + 22, 200, 8));
    }
    assert(frame.front() == 0xBEEF && frame.back() == 0xBEEF && page.front() == 0xBEEF && page.back() == 0xBEEF);
}

void instrumentTargets(bool daylight) {
    Frame frame{}, expected{};
    Canvas c(frame.data() + 1), reference(expected.data() + 1);
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    SignalViews views;
    views.openRaw();
    signal::RawSnapshot raw;
    raw.centerMHz = 2437;
    views.renderRaw(c, raw);
    const Frame plot = frame;
    assert(views.touchRaw(12, 220) == RawAction::Targets);
    ScanObservation selected;
    assert(views.touchRaw(20, 60, &selected) == RawAction::None);
    views.renderRawTargets(c, {}, nullptr, "SCAN FAILED");
    theme::drawMessage(reference, 189, "SCAN FAILED");
    assert(equalArea(frame, expected, 8, 189, 304, 12));
    assert(views.touchRaw(12, 220) == RawAction::Plot);
    views.renderRaw(c, raw);
    assert(frame == plot);

    auto list = targets();
    list.rows[0].channel = 14;  // 2484 MHz is outside the instrument's tuning range.
    list.rows[1].channel = 36;
    const auto picked = list.rows[4];
    assert(views.touchRaw(12, 220) == RawAction::Targets);
    views.renderRawTargets(c, list, &picked);
    const auto& p = c.palette();
    reference.clear();
    reference.text(8, 191, "PICKED NETWORK IS ON PAGE 2", p.secondary);
    assert(equalArea(frame, expected, 8, 191, 170, 8));
    reference.text(16, 68, "02:01:02:03:04:00  CH14 UNAVAILABLE", p.muted);
    assert(equalArea(frame, expected, 16, 68, 210, 8));
    assert(views.touchRaw(16, 60, &selected) == RawAction::None);
    assert(views.touchRaw(16, 82, &selected) == RawAction::None); // between rows
    const auto displayed = list.rows[1];
    list.rows[1].channel = 11;
    assert(views.touchRaw(16, 95, &selected) == RawAction::Select);
    assert(selected.bssid == displayed.bssid && selected.channel == displayed.channel && !views.asking());
    views.selectionResult(signal::TargetPick::Unavailable);
    views.renderRawTargets(c, list, &picked);
    theme::drawMessage(reference, 189, "CHANNEL UNAVAILABLE / CHOOSE ANOTHER");
    assert(views.wantsTargets() && equalArea(frame, expected, 8, 189, 304, 12));
    assert(views.touchRaw(107, 220) == RawAction::None); // Disabled PREV preserves the visible selection.
    assert(views.touchRaw(16, 95, &selected) == RawAction::Select && selected.bssid == displayed.bssid);
    views.renderRawTargets(c, list, &picked);
    assert(equalArea(frame, expected, 8, 189, 304, 12));
    assert(views.touchRaw(319, 220) == RawAction::None);
    assert(views.touchRaw(16, 60, &selected) == RawAction::None); // next page has yet to render
    views.renderRawTargets(c, list, &picked);
    assert(c.readPixel(10, 54) == p.accent);
    assert(views.touchRaw(16, 60, &selected) == RawAction::Select && selected.bssid == picked.bssid);
    assert(views.touchRaw(107, 220) == RawAction::None);
    views.renderRawTargets(c, list, &picked);
    assert(views.touchRaw(16, 60, &selected) == RawAction::None);
    assert(views.touchRaw(KeyX, KeyY) == RawAction::None);
    assert(views.touchRaw(16, 95, &selected) == RawAction::None && views.choosingMode());
    assert(views.touchRaw(ModeRowX, WardriveRowY) == RawAction::Recon && views.wantsTargets());
    assert(views.touchRaw(16, 95, &selected) == RawAction::Select);
    views.selectionResult(true);
    assert(!views.wantsTargets() && views.active());
}

// The target list and a plot drawn in the survey image belong to Vision. Their mode sheet
// leads back to RECON or on to Spectrum, which asks first while a survey runs.
void listModes(bool daylight) {
    signal::Snapshot s;
    auto list = targets();
    Frame a{}, b{};
    a.front() = a.back() = b.front() = b.back() = 0xBEEF;
    Canvas c(a.data() + 1), under(b.data() + 1);
    c.setDaylight(daylight);
    under.setDaylight(daylight);
    const auto& p = c.palette();
    SignalViews::Bssid picked{};
    const SignalViews::Bssid none{};
    const ModeRow open[ModeCount] = {{"BACK TO RECON"}, {"PLOTS ONE SIGNAL AS YOU MOVE"}, {"SWEEP THE BAND / WARDRIVE STOPS"}, fpvModeRow(true)};
    const ModeRow closed[ModeCount] = {{"BACK TO RECON"}, {"PLOTS ONE SIGNAL AS YOU MOVE"}, {"BUSY / TRY AGAIN WHEN THE WORK ENDS", false}, fpvModeRow(false)};

    SignalViews views;
    views.open();
    views.setModes(open, true);
    views.touch(KeyX, KeyY, picked);
    assert(!views.touch(ModeRowX, FpvRowY, picked) && views.asking());
    assert(!views.touch(ProceedX, AnswerY, picked) && views.takeMode() == Mode::Fpv && !views.takeMode());
    views.render(c, s, list);
    const Frame plain = a;
    {
        // The key stands in the heading row's corner, and the page count ends eight
        // columns short of it.
        Frame expected{};
        Canvas reference(expected.data() + 1);
        reference.setDaylight(daylight);
        reference.clear();
        ModeMenu{}.drawKey(reference);
        reference.text(264 - 48, 30, "PAGE 1/2", p.secondary);
        assert(equalArea(a, expected, 120, 18, 200, 31));
    }
    assert(!views.touch(KeyX, KeyY, picked) && views.choosingMode() && !views.asking() && views.wantsTargets());
    views.render(c, s, list);
    {
        // The frame is the list as it stands under the sheet, with VISION filled.
        b = plain;
        ModeMenu sheet;
        assert(sheet.touch(KeyX, KeyY, Mode::Vision, open) == ModeMenu::Pick::Taken);
        sheet.render(under, Mode::Vision, open);
        assert(a == b && a != plain);
        assert(c.readPixel(12, VisionRowY) == p.accent && c.readPixel(12, WardriveRowY) == p.panel);
    }
    // Nothing else answers: not a row of the list above the sheet, or the rail under it.
    for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{12, 60}, {12, 95}, {80, 238}, {280, 238}, {160, 129}}) {
        assert(!views.touch(x, y, picked) && views.choosingMode() && views.wantsTargets() && picked == none);
    }
    // The filled row changes nothing and gives the list back as it was.
    assert(!views.touch(ModeRowX, VisionRowY, picked) && !views.choosingMode() && views.wantsTargets());
    views.render(c, s, list);
    assert(a == plain);
    // WARDRIVE closes the list.
    views.touch(KeyX, KeyY, picked);
    assert(!views.touch(ModeRowX, WardriveRowY, picked) && !views.active() && !views.choosingMode());
    assert(!views.takeMode());

    // SPECTRUM asks before it takes the radio from a running survey.
    views.open();
    views.render(c, s, list);
    views.touch(KeyX, KeyY, picked);
    assert(!views.touch(ModeRowX, SpectrumRowY, picked) && views.asking() && !views.choosingMode());
    assert(!views.takeMode());
    views.render(c, s, list);
    {
        b = plain;
        Modal sheet;
        sheet.ask(questions::OpenSpectrum);
        sheet.render(under);
        assert(a == b);
    }
    // The key under the question takes no tap, and the filled answer changes nothing.
    assert(!views.touch(KeyX, KeyY, picked) && views.asking() && !views.choosingMode());
    assert(!views.touch(KeepX, AnswerY, picked) && !views.asking() && views.wantsTargets() && !views.takeMode());
    // The outlined one is taken once, and names no network.
    views.touch(KeyX, KeyY, picked);
    views.touch(ModeRowX, SpectrumRowY, picked);
    picked = none;
    assert(!views.touch(ProceedX, AnswerY, picked) && !views.asking() && picked == none);
    assert(views.takeMode() == Mode::Spectrum && !views.takeMode() && views.takeRawChannel() == 0 && views.wantsTargets());
    // Work that starts by itself while the question is up holds the answer, and says so.
    views.touch(KeyX, KeyY, picked);
    views.touch(ModeRowX, SpectrumRowY, picked);
    views.setModes(closed, true);
    views.setHandoff(false, "EXPORTING");
    views.render(c, s, list);
    assert(c.readPixel(164 + 4, 196 + 20) == p.background);
    {
        Frame expected = a;
        Canvas reference(expected.data() + 1);
        reference.setDaylight(daylight);
        Modal sheet;
        sheet.ask(questions::OpenSpectrum);
        reference.fillRect(312 - 54, sheet.top() + 14, 54, 8, p.background);
        reference.text(312 - 54, sheet.top() + 14, "EXPORTING", p.secondary);
        assert(equalArea(a, expected, 312 - 54, sheet.top() + 14, 54, 8));
    }
    assert(!views.touch(ProceedX, AnswerY, picked) && views.asking() && !views.takeMode());
    views.setModes(open, true);
    views.render(c, s, list);
    assert(c.readPixel(164 + 4, 196 + 20) == p.panel);
    assert(!views.touch(ProceedX, AnswerY, picked) && !views.asking() && views.takeMode() == Mode::Spectrum);

    // A paused or stopped survey has nothing to lose: SPECTRUM goes at once.
    views.setModes(open, false);
    views.touch(KeyX, KeyY, picked);
    assert(!views.touch(ModeRowX, SpectrumRowY, picked) && !views.asking() && !views.choosingMode());
    assert(views.takeMode() == Mode::Spectrum && !views.takeMode());
    // A closed way takes no tap, and the sheet stays up.
    views.setModes(closed, true);
    views.touch(KeyX, KeyY, picked);
    assert(!views.touch(ModeRowX, SpectrumRowY, picked) && views.choosingMode() && !views.asking() && !views.takeMode());
    // Opening the list again withdraws the sheet, a question left standing and an answer not yet taken.
    views.open();
    assert(!views.choosingMode());
    views.setModes(open, false);
    views.touch(KeyX, KeyY, picked);
    views.touch(ModeRowX, SpectrumRowY, picked);
    views.open();
    assert(!views.takeMode());
    // Until its owner has said otherwise, the way to Spectrum is closed.
    SignalViews fresh;
    fresh.open();
    fresh.touch(KeyX, KeyY, picked);
    assert(!fresh.touch(ModeRowX, SpectrumRowY, picked) && fresh.choosingMode() && !fresh.takeMode());
    assert(!fresh.touch(ModeRowX, WardriveRowY, picked) && !fresh.active());

    // A plot drawn here has the same key and the same sheet.
    views.setModes(open, true);
    views.render(c, s, list);
    assert(views.touch(12, 60, picked));
    views.selectionResult(true);
    s.hasTarget = true;
    s.target = list.rows[0];
    std::snprintf(s.target.ssid.data(), s.target.ssid.size(), "0123456789ABCDEFGHIJKLMNOPQRSTUV");
    views.render(c, s, list);
    const Frame plot = a;
    {
        // With no button the name runs to eight columns short of the key.
        Frame expected{};
        Canvas reference(expected.data() + 1);
        reference.setDaylight(daylight);
        reference.clear();
        reference.text(80, 26, "0123456789ABCDEFGHIJKLMNOPQR..", p.text);
        ModeMenu{}.drawKey(reference);
        assert(equalArea(a, expected, 80, 19, 240, 17));
        // With it the name ends four columns short of the button.
        views.render(c, s, list, true);
        reference.clear();
        reference.text(80, 26, "0123456789ABCDE..", p.text);
        assert(equalArea(a, expected, 80, 26, 106, 8));
    }
    views.touch(KeyX, KeyY, picked);
    assert(views.choosingMode() && !views.wantsTargets());
    views.render(c, s, list);
    {
        b = plot;
        ModeMenu sheet;
        sheet.touch(KeyX, KeyY, Mode::Vision, open);
        sheet.render(under, Mode::Vision, open);
        assert(a == b);
    }
    // The rail under the sheet neither closes the plot nor changes it.
    for (int x : {30, 150, 280}) {
        views.touch(x, 238, picked);
        assert(views.choosingMode() && views.active() && !views.wantsTargets());
    }
    views.touch(ModeRowX, SpectrumRowY, picked);
    assert(views.asking() && !views.wantsTargets());
    views.touch(ProceedX, AnswerY, picked);
    assert(views.takeMode() == Mode::Spectrum && views.active() && !views.wantsTargets());
    views.touch(KeyX, KeyY, picked);
    views.touch(ModeRowX, WardriveRowY, picked);
    assert(!views.active());
    assert(a.front() == 0xBEEF && a.back() == 0xBEEF && b.front() == 0xBEEF && b.back() == 0xBEEF);
}

// The target list stands strongest first and keeps still under a finger.
void listOrder() {
    SignalViews views;
    signal::Snapshot s;
    Frame frame{};
    Canvas c(frame.data() + 1);
    static signal::TargetList list;
    list = {};
    SignalViews::Bssid picked{};
    const auto id = [](unsigned i) { return SignalViews::Bssid{0x02, 0x01, 0x02, 0x03, 0x04, uint8_t(i)}; };
    const auto add = [&](unsigned i, int rssi) {
        auto& ap = list.rows[list.count];
        ap = {};
        ap.bssid = id(i);
        ap.channel = uint16_t(1 + i % 11);
        ap.rssi = int16_t(rssi);
        std::snprintf(ap.ssid.data(), ap.ssid.size(), "NET %u", i);
        list.agesMs[list.count++] = 100;
    };
    const auto at = [&](unsigned i) -> ScanObservation& {
        for (unsigned k = 0; k < list.count; ++k)
            if (list.rows[k].bssid == id(i)) return list.rows[k];
        assert(false);
        return list.rows[0];
    };
    // A network leaves the catalog, and the last slot's network moves into its slot.
    const auto drop = [&](unsigned i) {
        auto& gone = at(i);
        gone = list.rows[list.count - 1];
        list.rows[--list.count] = {};
    };
    // The network painted in a row of the page on show, or -1 for an empty row.
    const auto row = [&](unsigned r) {
        SignalViews::Bssid got{};
        return views.touch(12, 60 + int(r) * 35, got) ? int(got[5]) : -1;
    };
    const auto rows = [&](int a, int b, int d, int e) {
        views.render(c, s, list);
        return row(0) == a && row(1) == b && row(2) == d && row(3) == e;
    };
    const auto marked = [&](unsigned r) { return c.readPixel(11, 49 + int(r) * 35 + 10) == c.palette().accent; };
    // What the band between the rows and the rail holds: one line on the page color, from
    // the page's left margin, or nothing for an empty text.
    const auto says = [&](const char* text) {
        const auto& p = c.palette();
        std::array<uint16_t, Width * 8> line;
        line.fill(p.background);
        Canvas expected(line.data(), Width, 8);
        expected.text(8, 0, text, p.secondary);
        for (int y = 188; y < 204; ++y)
            for (int x = 0; x < Width; ++x)
                if (c.readPixel(x, y) != (y >= 191 && y < 199 ? line[(y - 191) * Width + x] : p.background)) return false;
        return true;
    };

    // Heard in this order. Networks 1 and 3 are equally strong.
    const int heard[] = {-80, -50, -70, -50, -90, -40};
    for (unsigned i = 0; i < 6; ++i) add(i, heard[i]);
    s.hasTarget = true;
    s.target = at(3);
    views.open();
    assert(rows(5, 1, 3, 2));              // Strongest first, and equals as they stood.
    assert(marked(2) && !marked(0) && !marked(1) && !marked(3)); // The mark goes with its network.
    assert(says(""));                      // With the mark on show there is nothing to add.
    // The rail is halved between the two turns: NEXT from x=160, PREV up to x=159.
    assert(!views.touch(160, 219, picked));
    assert(rows(0, 4, -1, -1));
    // A page without the mark says where the picked network stands. No row moves to say it.
    assert(says("PICKED NETWORK IS ON PAGE 1") && !marked(0) && !marked(1));
    // A notice has the same band, and stands there alone: the strip is as it is drawn
    // with nothing picked.
    views.render(c, s, list, false, "VISION BOOT FAILED / RETRY");
    assert(!says("PICKED NETWORK IS ON PAGE 1") && !says("") && c.readPixel(8, 189) == c.palette().accent);
    const Frame noticed = frame;
    s.hasTarget = false;
    views.render(c, s, list, false, "VISION BOOT FAILED / RETRY");
    assert(equalArea(noticed, frame, 0, 188, Width, 16));
    // With nothing picked there is nothing to find.
    views.render(c, s, list);
    assert(says(""));
    s.hasTarget = true;
    // A pick that has left the list is on no page.
    s.target.bssid = id(40);
    views.render(c, s, list);
    assert(says(""));
    s.target = at(3);
    views.touch(159, 219, picked);
    assert(rows(5, 1, 3, 2));
    assert(says(""));
    // A level that changes leaves its row where it is.
    at(2).rssi = -30;
    assert(rows(5, 1, 3, 2));
    // A greyed button turns no page, so it puts nothing in order either.
    views.touch(80, 219, picked);
    assert(rows(5, 1, 3, 2));
    // A network heard for the first time goes above the first row weaker than it, and
    // below one as strong.
    add(6, -45);
    assert(rows(5, 6, 1, 3));
    add(7, -45);
    assert(rows(5, 6, 7, 1));
    // One that has left gives its row up, wherever the catalog kept the others.
    drop(6);
    assert(rows(5, 7, 1, 3));
    // Turning a page puts the whole list in order again: 2 has stood at -30 since.
    views.touch(280, 219, picked);
    assert(rows(3, 0, 4, -1));
    at(4).rssi = -35; // On the last page NEXT is the greyed one, and a page back is a turn.
    views.touch(280, 219, picked);
    assert(rows(3, 0, 4, -1));
    views.touch(80, 219, picked);
    assert(rows(2, 4, 5, 7));
    // So does opening the list.
    at(4).rssi = -20;
    assert(rows(2, 4, 5, 7));
    views.open();
    assert(rows(4, 2, 5, 7));
    // And so does coming back to it from a plot.
    assert(views.touch(12, 60, picked) && picked == id(4));
    views.selectionResult(true);
    assert(views.active() && !views.wantsTargets());
    at(7).rssi = -10;
    views.render(c, s, list);
    views.touch(100, 220, picked);
    assert(views.wantsTargets() && rows(7, 4, 2, 5));

    // A full catalog is twelve pages, strongest on the first. The catalog's slots run weakest first here.
    list = {};
    for (unsigned i = 0; i < signal::MaxTargets; ++i) add(i, -90 + int(i));
    s.target = at(0); // The weakest of them is the pick: the last row of the last page.
    views.open();
    assert(rows(47, 46, 45, 44));
    assert(says("PICKED NETWORK IS ON PAGE 12"));
    for (unsigned turn = 1; turn <= 10; ++turn) views.touch(280, 219, picked), views.render(c, s, list);
    assert(says("PICKED NETWORK IS ON PAGE 12")); // still a page short of it
    views.touch(280, 219, picked);
    assert(rows(3, 2, 1, 0));
    assert(says("") && marked(3));
    views.touch(280, 219, picked); // There is no thirteenth page.
    assert(rows(3, 2, 1, 0));
    assert(frame.front() == 0 && frame.back() == 0);
}

// With nothing heard yet the list says so on one panel: what is missing in large lettering
// and, under it, a line of explanation in capitals as on every other page. No row takes a
// pick and neither PREV nor NEXT turns anything.
void emptyList(bool daylight) {
    SignalViews views;
    signal::Snapshot s;
    const signal::TargetList list{};
    Frame frame{}, expected{};
    Canvas c(frame.data() + 1), reference(expected.data() + 1);
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    views.open();
    views.render(c, s, list);
    reference.clear();
    reference.fillRect(8, 49, 304, 124, p.panel);
    theme::drawLabel(reference, 16, 85, "NO RECENT NETWORKS", p.text);
    reference.text(16, 111, "NETWORKS HEARD IN THE LAST 2 MIN APPEAR HERE.", p.secondary);
    // The panel, and the band between it and the rail, which holds nothing.
    assert(equalArea(frame, expected, 0, 49, Width, 204 - 49));
    const Frame empty = frame;
    SignalViews::Bssid picked{};
    const SignalViews::Bssid none{};
    for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{12, 60}, {160, 111}, {12, 165}, {80, 220}, {240, 220}}) {
        assert(!views.touch(x, y, picked) && picked == none && views.wantsTargets());
        views.render(c, s, list);
        assert(frame == empty);
    }
    assert(frame.front() == 0 && frame.back() == 0);
}

// A pick the Spectrum image takes restarts the unit, and no survey runs there. The list
// asks first, on the shared question sheet, and so does ADD RAW I/Q beside a plot.
void leavingWardrive(bool daylight) {
    SignalViews views;
    SignalViews::Bssid picked{};
    const SignalViews::Bssid none{};
    signal::Snapshot s;
    auto list = targets();
    std::snprintf(list.rows[0].ssid.data(), list.rows[0].ssid.size(), "COFFEE_AND_POOR_DECISIONS");
    list.rows[1].ssid = {};
    list.rows[2].channel = 14;
    Frame a{}, b{};
    a.front() = a.back() = b.front() = b.back() = 0xBEEF;
    Canvas c(a.data() + 1), under(b.data() + 1);
    c.setDaylight(daylight);
    under.setDaylight(daylight);
    const auto& p = c.palette();
    const auto rowY = [](int row) { return 60 + row * 35; };
    // A second list in the same state, and the sheet as the shared component draws it.
    const auto expectSheet = [&](const char* subject, bool canProceed = true) {
        SignalViews same;
        same.open();
        same.render(under, s, list);
        Modal sheet;
        sheet.ask(questions::OpenVision, subject);
        sheet.render(under, canProceed, "EXPORTING");
        return a == b;
    };

    views.open();
    // With no way to the Spectrum image a pick is plotted here, and nothing is asked.
    views.render(c, s, list);
    assert(views.touch(12, rowY(0), picked) && picked == list.rows[0].bssid && !views.asking());
    views.open();
    views.setHandoff(true);
    views.render(c, s, list);
    const auto plain = a;
    picked = none;
    assert(!views.touch(12, rowY(0), picked) && views.asking() && picked == none);
    // The frame is the list as it stands under the sheet, which names the network.
    views.render(c, s, list);
    assert(a != plain && expectSheet("COFFEE_AND_POOR_DECISIONS  CH1"));
    // Nothing under the sheet answers: not the row again, another row, or the rail.
    for (auto [x, y] : std::initializer_list<std::pair<int, int>>{
             {12, rowY(0)}, {12, rowY(1)}, {30, 238}, {160, 238}, {280, 238}, {160, 215}}) {
        assert(!views.touch(x, y, picked) && views.asking() && views.wantsTargets() && picked == none);
    }
    // The filled answer changes nothing.
    assert(!views.touch(KeepX, AnswerY, picked) && !views.asking() && views.wantsTargets() && picked == none);
    views.render(c, s, list);
    assert(a == plain);
    // The outlined one hands over the network that was tapped, once.
    assert(!views.touch(12, rowY(0), picked) && views.asking());
    assert(views.touch(ProceedX, AnswerY, picked) && picked == list.rows[0].bssid && !views.asking());

    // The survey goes on under the sheet, and a network heard for the first time can take
    // the row that was tapped. The question stays about the network that was tapped.
    views.open();
    views.render(c, s, list);
    assert(!views.touch(12, rowY(0), picked) && views.asking());
    auto moved = list;
    auto& louder = moved.rows[moved.count];
    louder = list.rows[5];
    louder.bssid[5] = 0x77;
    louder.rssi = -10;
    moved.agesMs[moved.count++] = 0;
    views.render(c, s, moved);
    picked = none;
    assert(views.touch(ProceedX, AnswerY, picked) && picked == list.rows[0].bssid);
    // With the sheet gone the same row is the newcomer's.
    views.setHandoff(false);
    views.render(c, s, moved);
    assert(views.touch(12, rowY(0), picked) && picked == louder.bssid);
    views.setHandoff(true);

    // A hidden network is named as its row names it.
    views.open();
    views.render(c, s, list);
    assert(!views.touch(12, rowY(1), picked) && views.asking());
    views.render(c, s, list);
    assert(expectSheet("<hidden>  CH2"));
    assert(!views.touch(KeepX, AnswerY, picked));

    // The instrument does not tune channel 14. That pick stays in Wardrive and is not asked.
    views.render(c, s, list);
    assert(views.touch(12, rowY(2), picked) && picked == list.rows[2].bssid && !views.asking());

    // The way there can close while the sheet is up, as when an export starts by itself.
    // The answer waits for it.
    views.open();
    views.render(c, s, list);
    assert(!views.touch(12, rowY(0), picked) && views.asking());
    views.setHandoff(false, "EXPORTING");
    views.render(c, s, list);
    assert(expectSheet("COFFEE_AND_POOR_DECISIONS  CH1", false));
    // The sheet says what the answer waits for beside its heading.
    assert(c.readPixel(312 - 54 - 10, 81 + 15) == p.secondary);
    assert(c.readPixel(164 + 4, 196 + 20) == p.background);
    picked = none;
    assert(!views.touch(ProceedX, AnswerY, picked) && views.asking() && picked == none);
    views.setHandoff(true);
    views.render(c, s, list);
    assert(c.readPixel(164 + 4, 196 + 20) == p.panel);
    assert(views.touch(ProceedX, AnswerY, picked) && picked == list.rows[0].bssid);

    // Opening the list again withdraws a question left standing.
    views.render(c, s, list);
    assert(!views.touch(12, rowY(0), picked) && views.asking());
    views.open();
    assert(!views.asking());

    // ADD RAW I/Q beside a plot drawn here goes the same way and asks the same thing.
    views.setHandoff(false);
    views.render(c, s, list);
    assert(views.touch(12, rowY(0), picked));
    views.selectionResult(true);
    s.hasTarget = true;
    s.target = list.rows[0];
    views.render(c, s, list, true);
    const auto plot = a;
    views.touch(251, 31, picked);
    assert(views.asking() && views.takeRawChannel() == 0);
    views.render(c, s, list, true);
    {
        b = plot;
        Modal sheet;
        sheet.ask(questions::OpenVision, "COFFEE_AND_POOR_DECISIONS  CH1");
        sheet.render(under);
        assert(a == b && a != plot);
    }
    // The rail under the sheet neither closes the plot nor changes it.
    for (int x : {30, 100, 200, 280}) {
        views.touch(x, 238, picked);
        assert(views.asking() && views.active() && !views.wantsTargets());
    }
    views.touch(KeepX, AnswerY, picked);
    assert(!views.asking() && views.takeRawChannel() == 0);
    views.render(c, s, list, true);
    assert(a == plot);
    // The button goes while the Spectrum image cannot take the plot, and the answer with it.
    views.touch(251, 31, picked);
    assert(views.asking());
    views.render(c, s, list, false);
    assert(c.readPixel(164 + 4, 196 + 20) == p.background);
    views.touch(ProceedX, AnswerY, picked);
    assert(views.asking() && views.takeRawChannel() == 0);
    views.render(c, s, list, true);
    views.touch(ProceedX, AnswerY, picked);
    assert(!views.asking() && views.takeRawChannel() == list.rows[0].channel && views.takeRawChannel() == 0);
    // No button, no question.
    views.render(c, s, list, false);
    views.touch(251, 31, picked);
    assert(!views.asking() && views.takeRawChannel() == 0);
    assert(a.front() == 0xBEEF && a.back() == 0xBEEF && b.front() == 0xBEEF && b.back() == 0xBEEF);
}

void pendingLaunch(bool daylight) {
    Frame frame{}, expected{};
    Canvas c(frame.data() + 1), reference(expected.data() + 1);
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    SignalViews views;
    SignalViews::Bssid picked{};
    const auto list = targets();
    signal::Snapshot s;
    views.open();
    views.setHandoff(true);
    views.render(c, s, list);
    assert(!views.touch(16, 60, picked) && views.asking());
    assert(views.touch(ProceedX, AnswerY, picked) && picked == list.rows[0].bssid);
    s.hasTarget = true;
    s.target = list.rows[0];
    views.setHandoff(false); // The accepted command owns the survey until it finishes.
    views.render(c, s, list, false, "VISION BOOT FAILED / RETRY", Mode::Vision);
    const auto pending = frame;
    assert(c.readPixel(10, 59) == p.accent && c.readPixel(297, 62) == p.panel);
    reference.fillRect(0, 204, Width, 36, p.panel);
    theme::drawLabel(reference, 12, 207, "OPENING VISION", p.text);
    reference.text(12, 227, "RESTART REQUESTED", p.secondary);
    assert(equalArea(frame, expected, 12, 207, 200, 28));
    for (auto tap : {std::pair{16, 95}, {KeyX, KeyY}, {240, 220}}) {
        assert(!views.touch(tap.first, tap.second, picked));
        assert(picked == s.target.bssid && views.wantsTargets() && !views.choosingMode());
    }
    views.render(c, s, list, false, nullptr, Mode::Vision);
    assert(frame == pending);
    views.render(c, s, list, false, "VISION BOOT FAILED / RETRY");
    theme::drawMessage(reference, 189, "VISION BOOT FAILED / RETRY");
    assert(equalArea(frame, expected, 8, 189, 304, 12));
    assert(views.touch(16, 95, picked) && picked == list.rows[1].bssid);
    views.selectionResult(true);
    s.target = list.rows[1];
    for (Mode opening : {Mode::Vision, Mode::Spectrum}) {
        views.render(c, s, list, true, nullptr, opening);
        assert(!views.touch(200, 32, picked) && !views.asking());
        assert(!views.touch(KeyX, KeyY, picked) && !views.choosingMode());
        assert(!views.touch(45, 219, picked) && !views.wantsTargets());
        assert(!views.takeRawChannel() && !views.takeMode());
    }
    views.render(c, s, list, true, "ANALYSER IMAGE UNAVAILABLE");
    assert(!views.touch(45, 219, picked) && views.wantsTargets());
}

int main() {
    instrumentTargets(false);
    instrumentTargets(true);
    pendingLaunch(false);
    pendingLaunch(true);
    listOrder();
    emptyList(false);
    emptyList(true);
    leavingWardrive(false);
    leavingWardrive(true);
    listModes(false);
    listModes(true);
    rawModes(false);
    rawModes(true);
    check(false);
    check(true);
    plotRail(false);
    plotRail(true);
    spectrumHeat(false);
    spectrumHeat(true);
    unknownSweep(false);
    unknownSweep(true);
    silences(false);
    silences(true);
    postureSwitch();
    rawField(false);
    rawField(true);
    bothReadings(false);
    bothReadings(true);
    fittedBearing(false);
    fittedBearing(true);
    for (bool day : {false, true}) for (bool raw : {false, true}) fanPalette(day, raw);
}
