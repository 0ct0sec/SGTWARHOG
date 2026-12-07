#include "warhog/spectrum_ui.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <set>
#include <utility>

using namespace warhog;
using ui::SpectrumAction;
using ui::SpectrumReceiver;
using ui::SpectrumUi;

namespace {
using Pixels = std::array<uint16_t, ui::Width * ui::Height + 2>;
uint16_t pixelAt(const Pixels& pixels, int x, int y) {
    return pixels[1 + y * ui::Width + x];
}
Pixels render(const SpectrumUi& screen, bool daylight = false) {
    Pixels pixels{};
    pixels.front() = pixels.back() = 0x1234;
    ui::Canvas c(pixels.data() + 1);
    c.setDaylight(daylight);
    screen.render(c);
    assert(pixels.front() == 0x1234 && pixels.back() == 0x1234);
    return pixels;
}
// The mode key in the header's corner and the rows of the sheet it raises.
constexpr int KeyX = 292, KeyY = 17, ModeRowX = 160, WardriveRowY = 112, VisionRowY = 147, SpectrumRowY = 182, FpvRowY = 217;
SpectrumAction pickMode(SpectrumUi& s, int rowY) {
    assert(!s.choosingMode());
    assert(s.touch(KeyX, KeyY) == SpectrumAction::None && s.choosingMode());
    const auto action = s.touch(ModeRowX, rowY);
    assert(!s.choosingMode());
    return action;
}
void expectLabel(const Pixels& pixels, int x, int y, const char* label, uint16_t ink,
                 uint16_t background = ui::Classic.background) {
    std::array<uint16_t, ui::Width * 8> region{};
    region.fill(background);
    ui::Canvas c(region.data(), ui::Width, 8);
    c.text(0, 0, label, ink);
    for (int j = 0; j < 8; ++j) {
        for (unsigned i = 0; i < std::strlen(label) * 6; ++i) {
            assert(pixels[1 + x + i + (y + j) * ui::Width] == region[i + j * ui::Width]);
        }
    }
}
void expectActivity(const Pixels& pixels, const char* label, ui::theme::ActivityMark mark,
                    const ui::Palette& p) {
    using ui::theme::ActivityMark;
    const bool paused = mark == ActivityMark::Paused;
    const auto face = paused ? p.accent : p.panel;
    const auto ink = paused ? p.onAccent : p.secondary;
    expectLabel(pixels, 49, 39, label, paused ? p.onAccent : p.text, face);
    // At the center row the play triangle is solid, the pause bars are separated
    // and the waiting outline has a single pixel at either side.
    for (int x = 0; x < 7; ++x) {
        const bool lit = mark == ActivityMark::Running || x == 0 || x == 6 || (paused && (x == 1 || x == 5));
        assert(pixelAt(pixels, 39 + x, 42) == (lit ? ink : face));
    }
}
void expectMeasurement(const Pixels& pixels, const char* source, const char* frequency,
                       const char* level, const ui::Palette& p) {
    expectLabel(pixels, 9, 164, source, p.accent, p.panel);
    auto expectNumber = [&](int x, const char* value, const char* unit) {
        std::array<uint16_t, ui::Width * 14> number{};
        ui::Canvas expected(number.data(), ui::Width, 14);
        expected.clear(p.panel);
        ui::theme::drawLabel(expected, 0, 0, value, p.text);
        const int width = ui::theme::labelWidth(value);
        for (int y = 0; y < 14; ++y)
            for (int dx = 0; dx < width; ++dx)
                assert(pixelAt(pixels, x + dx, 160 + y) == expected.readPixel(dx, y));
        expectLabel(pixels, x + width + 3, 166, unit, p.secondary, p.panel);
    };
    expectNumber(39, frequency, "MHz");
    expectNumber(163, level, "dBFS");
}
void batteryHeader() {
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        SpectrumUi s;
        expectLabel(render(s, daylight), 108, 16, "--", p.muted, p.panel);
        s.setBattery({4200, 100, WARHOG_BATTERY_TREND_FALLING, 135}, false);
        auto check = [&](int x, const char* detail) {
            const auto frame = render(s, daylight);
            expectLabel(frame, x, 16, "~100%", p.muted, p.panel);
            expectLabel(frame, x + 33, 16, "4.20V", p.text, p.panel);
            expectLabel(frame, x, 25, detail, p.secondary, p.panel);
        };
        check(108, "~2h15 LEFT");       // Trace
        s.touch(105, 226);             // ISO
        check(108, "~2h15 LEFT");
        s.touch(32, 220);              // Setup
        check(108, "~2h15 LEFT");
        s.touch(210, 15);              // 2.4 GHz sweep, the longest title
        check(174, "~2h15 LEFT");
        s.touch(120, 220);             // 5 GHz sweep
        s.setBattery({4200, 100, WARHOG_BATTERY_TREND_STEADY, -1}, true);
        check(174, "USB V FLAT");
        s.setBattery({4200, 100, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, true);
        check(174, "USB V HELD");
        assert(pickMode(s, WardriveRowY) == SpectrumAction::Exit);
    }
}
void expectEmpty(const Pixels& pixels, const char* message, const ui::Palette& p) {
    expectLabel(pixels, 8, 163, message, p.secondary, p.panel);
}
// Receiver status uses the shared message strip: panel, accent bar, then text ink.
void expectMessage(const Pixels& pixels, int y, const char* text, const ui::Palette& p = ui::Classic) {
    Pixels expected{};
    ui::Canvas c(expected.data() + 1);
    c.fillRect(8, y, 304, 12, p.panel);
    c.fillRect(8, y, 2, 12, p.accent);
    c.text(15, y + 2, text, p.text);
    for (int j = y; j < y + 12; ++j) {
        for (int i = 8; i < 312; ++i) {
            assert(pixels[1 + i + j * ui::Width] == expected[1 + i + j * ui::Width]);
        }
    }
}
spectrum::Frame signal(int peak, int gain) {
    spectrum::Frame f{};
    std::fill_n(f.dbfs, spectrum::Columns, -100);
    f.dbfs[peak] = -9;
    f.binHz = 39062.5f;
    f.rbwHz = 1.5f * f.binHz;
    f.peakOffsetHz = (peak - 128) * 2 * f.binHz;
    f.peakDbfs = -8.7f;
    f.medianDbfs = -100.0f;
    f.hasPeak = true;
    f.gainIndex = uint8_t(gain);
    return f;
}
void historyAndMarkers() {
    SpectrumUi screen;
    const auto& p = ui::Classic;
    expectEmpty(render(screen), "WAITING FOR FIRST I/Q BURST", p);
    for (int i = 0; i < 72; ++i) screen.ingest(signal(i, 21));
    auto first = render(screen);
    expectMeasurement(first, "PEAK", "2407.547", "-8.7", p);
    // One row per newest-to-oldest burst, even after two complete ring wraps.
    for (int age = 0; age < 32; ++age) {
        const int bright = 37 + 71 - age;
        auto row = first.begin() + 1 + (114 + age) * ui::Width;
        assert(row[bright] != row[bright + 1]);
    }
    screen.touch(37, 80);
    expectMeasurement(render(screen), "MARK", "2402.000", "-100", p);
    screen.touch(290, 166);
    assert(render(screen) == first);
    screen.touch(195, 226);
    assert(screen.frozen());
    const auto frozen = render(screen);
    screen.ingest(signal(177, 39));
    assert(render(screen) == frozen);
    screen.setStatus("CAPTURE FAILED", SpectrumReceiver::Retrying);
    expectMessage(render(screen), 185, "CAPTURE FAILED");
    screen.touch(195, 226);
    screen.ingest(signal(177, 39));
    assert(render(screen)[1 + 31 + 114 * ui::Width] == p.text);
    screen.touch(270, 226);
    screen.ingest(signal(191, 39));
    const auto held = render(screen);
    assert(held[1 + 37 + 177 + 57 * ui::Width] == p.secondary);
    screen.touch(105, 226);
    assert(render(screen) != held);
    assert(render(screen, true) != render(screen));
    assert(pickMode(screen, WardriveRowY) == SpectrumAction::Exit);
}
void waterfallScale() {
    SpectrumUi s;
    auto f = signal(255, 12);
    for (int level = 0; level < 16; ++level) f.dbfs[level] = int8_t(-90 + level * 6);
    s.ingest(f);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto pixels = render(s, daylight);
        const auto at = [&](int x, int y) { return pixels[1 + y * ui::Width + x]; };
        assert(at(37, 114) == p.panel);
        assert(at(52, 114) != p.panel && at(52, 114) != p.text);
        assert(at(37, 115) == p.background); // No older burst in this row.
        // Relative luminance should stay ordered as the thermal ramp changes hue.
        auto luminance = [](uint16_t rgb) {
            auto linear = [](double channel) {
                return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * linear((rgb >> 11) / 31.0) + 0.7152 * linear(((rgb >> 5) & 63) / 63.0) +
                   0.0722 * linear((rgb & 31) / 31.0);
        };
        for (int level = 1; level < 16; ++level) {
            const auto previous = luminance(at(36 + level, 114));
            const auto current = luminance(at(37 + level, 114));
            assert(daylight ? current < previous : current > previous);
        }
        for (int dy = 0; dy < 32; ++dy) {
            const int level = (31 - dy) * 15 / 31;
            assert(at(300, 114 + dy) == at(37 + level, 114));
        }
    }
}
void expectHeatRise(const Pixels& pixels, int x, std::initializer_list<int> heights,
                    const std::array<uint16_t, 16>& ramp) {
    auto previous = ramp.end();
    for (int y : heights) {
        const auto found = std::find(ramp.begin(), ramp.end(), pixelAt(pixels, x, y));
        assert(found != ramp.end());
        assert(previous == ramp.end() || found > previous);
        previous = found;
    }
}
void traceHeatFill() {
    constexpr int x = 37 + 80;
    SpectrumUi screen;
    auto burst = signal(255, 12);
    for (int level = 0; level < 16; ++level) burst.dbfs[level] = int8_t(-90 + level * 6);
    std::fill_n(burst.dbfs + 75, 11, -12);
    screen.ingest(burst);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto pixels = render(screen, daylight);
        // Read the 16 displayed waterfall colors in order of increasing dBFS.
        std::array<uint16_t, 16> ramp{};
        for (int level = 0; level < 16; ++level) ramp[level] = pixelAt(pixels, 37 + level, 114);
        expectHeatRise(pixels, x, {103, 87, 74, 63}, ramp);
        // A flat plateau makes the full live contour and its background unambiguous.
        // The row under the line is the hot fill. The page color is left between them.
        assert(pixelAt(pixels, x, 59) == p.text);
        assert(pixelAt(pixels, x, 60) == p.background);
        assert(pixelAt(pixels, x, 55) == pixelAt(pixels, x + 20, 55));
        assert(pixelAt(pixels, x, 87) != pixelAt(pixels, x + 20, 87));

        screen.touch(105, 226); // The same burst is the front ridge in ISO.
        const auto iso = render(screen, daylight);
        constexpr int isoX = 103;
        expectHeatRise(iso, isoX, {139, 126, 116}, ramp);
        assert(pixelAt(iso, isoX, 110) == p.text);
        assert(pixelAt(iso, isoX, 105) == pixelAt(iso, isoX + 20, 105));
        screen.touch(105, 226);
    }

    screen.touch(270, 226); // Keep the high plateau in max hold as the live level falls.
    std::fill_n(burst.dbfs + 75, 11, -72);
    screen.ingest(burst);
    const auto live = render(screen);
    assert(pixelAt(live, x, 74) == pixelAt(live, x + 20, 74));
    screen.touch(195, 226);
    screen.touch(x + 25, 115); // Inspect the earlier burst, clear of the sampled column.
    const auto older = render(screen);
    assert(pixelAt(older, x, 74) != pixelAt(older, x + 20, 74));
    assert(pixelAt(older, x, 114) == pixelAt(live, x, 114));
    assert(pixelAt(older, x, 115) == pixelAt(live, x, 115));
}
void isoHoldAtLiveRidge() {
    SpectrumUi screen;
    screen.touch(270, 226); // Max hold.
    screen.touch(105, 226); // Isometric history.
    spectrum::Frame burst{};
    std::fill_n(burst.dbfs, 190, -41);
    std::fill(burst.dbfs + 190, std::end(burst.dbfs), -60);
    screen.ingest(burst);
    std::fill_n(burst.dbfs, 100, -45);
    std::fill(burst.dbfs + 100, burst.dbfs + 220, -42);
    std::fill(burst.dbfs + 220, std::end(burst.dbfs), -90);
    screen.ingest(burst);
    screen.touch(98, 100); // The marker crosses the retained plateau at x=96.
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto frame = render(screen, daylight);
        // A one-pixel difference remains visible, including the break in the hold line.
        assert(pixelAt(frame, 80, 123) == p.secondary && pixelAt(frame, 85, 123) == p.background);
        assert(pixelAt(frame, 80, 124) == p.text && pixelAt(frame, 80, 125) == p.background);
        assert(pixelAt(frame, 96, 123) == p.text);
        // -41 and -42 dBFS round to the same display height on this part of the plateau.
        assert(pixelAt(frame, 160, 123) == p.text);
        // The descending front edge spans both the historical ridge and the held slope.
        for (int y = 123; y <= 144; ++y) assert(pixelAt(frame, 222, y) == p.text);
    }
}
void controlsAndErrorRecovery() {
    SpectrumUi s;
    assert(pickMode(s, WardriveRowY) == SpectrumAction::Exit);
    s.touch(270, 212); // max hold active when opening settings
    s.ingest(signal(128, 45));
    s.setGainMax(48);
    s.touch(20, 212);
    assert(pickMode(s, WardriveRowY) == SpectrumAction::Exit);
    assert(s.touch(280, 70) == SpectrumAction::Reconfigure);
    assert(s.settings().centerMHz == 2417);
    for (int i = 0; i < 32; ++i) s.touch(280, 70);
    assert(s.settings().centerMHz == 2483 && s.touch(280, 70) == SpectrumAction::None);
    const auto upperLimit = render(s);
    assert(pixelAt(upperLimit, 211, 79) == ui::Classic.accent);
    expectLabel(upperLimit, 80, 78, "2400", ui::Classic.secondary, ui::Classic.panel);
    expectLabel(upperLimit, 217, 78, "2483", ui::Classic.secondary, ui::Classic.panel);
    s.touch(30, 104);
    assert(s.settings().centerMHz == 5180);
    for (int i = 0; i < 48; ++i) s.touch(33, 70);
    assert(s.settings().centerMHz == 5150);
    s.touch(30, 104);
    assert(s.settings().centerMHz == 2483);
    s.touch(30, 104);
    assert(s.settings().centerMHz == 5150);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto tuned = render(s, daylight);
        assert(tuned[1 + 9 + 60 * ui::Width] == p.background);
        assert(tuned[1 + 254 + 60 * ui::Width] == p.panel);
        assert(pixelAt(tuned, 109, 79) == p.accent);
        expectLabel(tuned, 80, 78, "5150", p.secondary, p.panel);
        expectLabel(tuned, 217, 78, "5895", p.secondary, p.panel);
        expectLabel(tuned, 112, 54, "CENTRE FREQUENCY", p.secondary, p.panel);
        // The tuning controls share a face above the acquisition and gain rows.
        expectLabel(tuned, 168, 92, "TUNING STEP", p.secondary, p.panel);
        assert(pixelAt(tuned, 160, 86) == p.edge && pixelAt(tuned, 160, 87) == p.panel);
        assert(pixelAt(tuned, 160, 123) == p.background);
        expectLabel(tuned, 114, 130, "IF BANDWIDTH", p.secondary, p.panel);
        expectLabel(tuned, 220, 130, "FFT SIZE", p.secondary, p.panel);
        for (const int divider : {106, 212}) {
            assert(pixelAt(tuned, divider, 128) == p.panel);
            assert(pixelAt(tuned, divider, 144) == p.edge);
        }
        expectLabel(tuned, 12, 167, "GAIN MODE", p.secondary, p.panel);
        // Both gain steps show broken edges while automatic gain owns the value.
        for (const int x : {166, 246}) {
            assert(pixelAt(tuned, x, 166) == p.edge && pixelAt(tuned, x + 4, 166) == p.background);
        }
    }
    std::set<int> rates, fftSizes, filters;
    for (int i = 0; i < 6; ++i) {
        assert(s.touch(20, 143) == SpectrumAction::Reconfigure);
        rates.insert(s.settings().rateMHz);
        assert(s.touch(245, 143) == SpectrumAction::Reconfigure);
        fftSizes.insert(s.settings().fftSize);
        assert(s.touch(140, 143) == SpectrumAction::Reconfigure);
        filters.insert(s.settings().filterMHz);
    }
    assert(rates == std::set<int>({4, 8, 10, 20, 40, 80}));
    assert(fftSizes == std::set<int>({256, 512, 1024}));
    assert(filters == std::set<int>({0, 11, 20, 40, 48}));
    assert(s.touch(193, 183) == SpectrumAction::None); // AGC
    s.ingest(signal(148, 46));
    assert(s.touch(29, 183) == SpectrumAction::Reconfigure);
    assert(!s.settings().autoGain && s.settings().gainIndex == 46);
    for (bool daylight : {false, true}) {
        const auto fixed = render(s, daylight);
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        assert(pixelAt(fixed, 166, 166) == p.panel && pixelAt(fixed, 246, 166) == p.panel);
    }
    assert(s.touch(280, 183) == SpectrumAction::Reconfigure);
    assert(s.settings().gainIndex == 47);
    s.setGainMax(40);
    assert(s.settings().gainIndex == 40);
    assert(s.touch(280, 183) == SpectrumAction::None);
    s.setStatus("INIT FAILED", SpectrumReceiver::Unavailable);
    s.touch(280, 70);
    const auto setupFault = render(s);
    expectMessage(setupFault, 38, "INIT FAILED");
    expectLabel(setupFault, 112, 54, "CENTRE FREQUENCY", ui::Classic.secondary, ui::Classic.panel);
    s.touch(280, 220);
    const auto changed = render(s);
    expectEmpty(changed, "NO BURSTS CAPTURED", ui::Classic);
    expectActivity(changed, "RX STOPPED", ui::theme::ActivityMark::Idle, ui::Classic);
    expectMessage(changed, 185, "INIT FAILED");
}
// The plot toolbar sizes each button to its label. Drawing and touch share the edges.
void toolbarEdges() {
    SpectrumUi s;
    const auto plot = render(s);
    const auto& p = ui::Classic;
    s.touch(69, 239); // the last column of TUNE opens the setup page
    assert(render(s) != plot);
    s.touch(300, 220);
    assert(render(s) == plot);
    s.touch(70, 200); // the first column of the view toggle
    assert(render(s) != plot);
    s.touch(139, 239);
    assert(render(s) == plot);
    s.touch(140, 200);
    assert(s.frozen());
    // A tab stands alone, as on the survey rail: no divider on either side of it.
    const auto stopped = render(s);
    for (int x : {70, 222}) assert(pixelAt(plot, x, 220) == p.edge);
    assert(pixelAt(stopped, 70, 220) == p.edge);
    assert(pixelAt(stopped, 222, 220) == p.panel);
    for (int x = 138; x <= 141; ++x)
        assert(pixelAt(plot, x, 220) == p.background && pixelAt(stopped, x, 220) == p.background);
    s.touch(221, 239);
    assert(!s.frozen() && render(s) == plot);
    s.touch(222, 200); // The selected surface appears even before the first burst.
    const auto held = render(s);
    int changed = 0, accent = 0;
    for (int y = 200; y < ui::Height; ++y)
        for (int x = 0; x < ui::Width; ++x) {
            if (pixelAt(plot, x, y) == pixelAt(held, x, y)) continue;
            assert(x >= 222);
            ++changed;
            if (pixelAt(held, x, y) == p.accent) ++accent;
        }
    assert(changed > 0 && accent > 0);
    s.touch(319, 239);
    assert(render(s) == plot);
}
void plotReadoutGroups() {
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        SpectrumUi s;
        auto burst = signal(148, 46);
        burst.gainChanged = true;
        s.ingest(burst);
        for (bool iso : {false, true}) {
            if (iso) s.touch(105, 226);
            const auto view = render(s, daylight);
            expectLabel(view, 8, 177, "RBW 58.6 kHz", p.secondary, p.background);
            expectLabel(view, 8, 187, "BIN 39.1 kHz", p.secondary, p.background);
            expectLabel(view, 113, 177, "IF AUTO", p.secondary, p.background);
            expectLabel(view, 113, 187, "AGC G46 VAR", p.muted, p.background);
            expectLabel(view, 222, 177, "30 dB/DIV", p.muted, p.background);
            expectLabel(view, 222, 187, iso ? "1 BURST/RIDGE" : "1 BURST/ROW", p.muted, p.background);
        }
        s.setStatus("MISSED CAPTURE", SpectrumReceiver::Retrying);
        const auto fault = render(s, daylight);
        expectLabel(fault, 113, 177, "BIN 39.1 kHz", p.secondary, p.background);
        expectLabel(fault, 222, 177, "IF AUTO", p.secondary, p.background);
        expectMessage(fault, 185, "MISSED CAPTURE", p);

        s.touch(210, 15);
        s.touch(120, 220);
        const auto sweep = render(s, daylight);
        expectLabel(sweep, 8, 39, "dBFS", p.secondary, p.background);
        expectActivity(sweep, "SWEEPING", ui::theme::ActivityMark::Running, p);
        expectLabel(sweep, 122, 39, "PASS 1", p.text, p.panel);
        expectLabel(sweep, 180, 39, "DWELL 1/124", p.secondary, p.panel);
        for (int x = 158; x <= 161; ++x) assert(pixelAt(sweep, x, 220) == p.background);
    }
}
void acquisitionStatus() {
    using ui::theme::ActivityMark;
    for (const bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        SpectrumUi s;
        expectActivity(render(s, daylight), "WAITING", ActivityMark::Idle, p);
        s.setStatus("RECEIVER INIT FAILED", SpectrumReceiver::Unavailable);
        s.touch(210, 15);
        expectActivity(render(s, daylight), "RX STOPPED", ActivityMark::Idle, p);
        s.setNotice("WARDRIVE BOOT FAILED");
        const auto unavailable = render(s, daylight);
        expectActivity(unavailable, "RX STOPPED", ActivityMark::Idle, p);
        expectMessage(unavailable, 185, "WARDRIVE BOOT FAILED", p);
        s.touch(280, 220); // Return to the trace, then simulate a successful tune.
        s.setStatus(nullptr);
        auto burst = signal(148, 46);
        burst.clipped = true;
        for (int i = 0; i < 32; ++i) s.ingest(burst);
        s.touch(100, 220); // ISO shows at most 24 ridges.
        s.touch(240, 220); // Max hold changes the plot legend.
        s.touch(30, 220);  // Opening the tuning controls keeps acquisition running.
        s.touch(150, 220);
        expectActivity(render(s, daylight), "LIVE BURSTS", ActivityMark::Running, p);
        s.touch(270, 220); // Return to the plot and arm.
        s.touch(295, 220);
        const auto armed = render(s, daylight);
        expectActivity(armed, "LIVE BURSTS", ActivityMark::Running, p);
        expectLabel(armed, 120, 39, "ARMED -60 dBFS", p.text, p.panel);
        expectLabel(armed, 209, 39, "24/24 BURSTS", p.secondary, p.panel);
        expectLabel(armed, 286, 39, "CLIP", p.onAccent, p.accent);
        expectLabel(armed, 136, 5, "MAX HOLD", p.secondary, p.panel);
        s.setNotice("WARDRIVE BOOT FAILED");
        expectActivity(render(s, daylight), "LIVE BURSTS", ActivityMark::Running, p);
        s.setStatus("MISSED CAPTURE", SpectrumReceiver::Retrying);
        const auto missed = render(s, daylight);
        expectActivity(missed, "RETRYING", ActivityMark::Idle, p);
        expectLabel(missed, 209, 39, "LAST BURST", p.secondary, p.panel);
        expectLabel(missed, 120, 39, "ARMED -60 dBFS", p.text, p.panel);
        s.ingest(burst);
        const auto hit = render(s, daylight);
        expectActivity(hit, "TRIGGERED", ActivityMark::Paused, p);
        expectLabel(hit, 120, 39, "TRIG -60 dBFS", p.secondary, p.panel);
        s.touch(32, 220);
        expectActivity(render(s, daylight), "TRIGGERED", ActivityMark::Paused, p);
        s.touch(210, 15);
        s.touch(120, 220); // Five GHz covers 124 dwells.
        spectrum::Sweep::Dwell dwell{};
        for (int i = 0; i < 123; ++i) s.finishSweepDwell(&dwell, i * 30);
        const auto running = render(s, daylight);
        expectActivity(running, "SWEEPING", ActivityMark::Running, p);
        expectLabel(running, 180, 39, "DWELL 124/124", p.secondary, p.panel);
        assert(pixelAt(running, 265, 41) == p.accent);
        s.touch(200, 220);
        const auto paused = render(s, daylight);
        expectActivity(paused, "PAUSED", ActivityMark::Paused, p);
        for (int y = 37; y < 48; ++y)
            for (int x = 118; x < 312; ++x)
                assert(pixelAt(running, x, y) == pixelAt(paused, x, y));
        s.touch(200, 220);
        s.finishSweepDwell(&dwell, 3720);
        const auto next = render(s, daylight);
        expectLabel(next, 122, 39, "PASS 2", p.text, p.panel);
        expectLabel(next, 180, 39, "DWELL 1/124", p.secondary, p.panel);
        expectLabel(next, 8, 177, "SHOWN PASS", p.secondary, p.panel);
        expectLabel(next, 74, 177, "1", p.text, p.panel);
    }
}
void freezeBetweenRetries() {
    using ui::theme::ActivityMark;
    for (const bool rearm : {false, true}) {
        SpectrumUi s;
        const auto& p = ui::Classic;
        s.ingest(signal(148, 10));
        s.ingest(signal(149, 11));
        s.touch(30, 220);
        s.touch(150, 220); // Set the trigger to -60 dBFS.
        s.touch(270, 220);
        s.setStatus("MISSED CAPTURE / RETRYING", SpectrumReceiver::Retrying);
        s.touch(185, 220);
        const auto held = render(s);
        expectActivity(held, "FROZEN", ActivityMark::Paused, p);
        s.touch(195, 192);
        const auto old = render(s);
        expectLabel(old, 8, 177, "1 BURST AGO", p.text, p.panel);
        expectLabel(old, 8, 187, "AGC G10", p.secondary, p.panel);
        s.touch(rearm ? 295 : 185, 220);
        assert(!s.frozen() && s.triggerArmed() == rearm);
        expectActivity(render(s), "LIVE BURSTS", ActivityMark::Running, p);
        s.ingest(signal(150, 12));
        assert(s.frozen() == rearm);
        assert(pixelAt(render(s), 31, 114) == p.text); // The next burst still records the gap.
    }
    SpectrumUi s;
    s.setStatus("MISSED CAPTURE / RETRYING", SpectrumReceiver::Retrying);
    s.setNotice("WARDRIVE BOOT FAILED");
    s.touch(185, 220);
    expectMessage(render(s), 185, "WARDRIVE BOOT FAILED");
    s.touch(185, 220);
    s.setStatus("RECEIVER INIT FAILED", SpectrumReceiver::Unavailable);
    s.touch(185, 220);
    expectMessage(render(s), 185, "RECEIVER INIT FAILED");
    s.touch(185, 220);
    expectActivity(render(s), "RX STOPPED", ActivityMark::Idle, ui::Classic);
}
void rankedPeaks() {
    SpectrumUi s;
    auto f = signal(140, 12);
    f.dbfs[60] = -30;
    f.peakCount = 2;
    f.peaks[0] = {f.peakOffsetHz, f.peakDbfs};
    f.peaks[1] = {(60 - 128) * 2 * f.binHz, -30};
    s.ingest(f);
    const auto marked = render(s);
    const int y = 108 - (60 * 57 / 90) - 6;
    assert(marked[1 + 37 + 60 + y * ui::Width] == ui::Classic.secondary);
    f.peakCount = 0;
    s.ingest(f);
    assert(render(s)[1 + 37 + 60 + y * ui::Width] != ui::Classic.secondary);

    // Full-scale peaks keep both marks inside the frame, clear of the legend row above it.
    SpectrumUi loud;
    f.dbfs[140] = f.dbfs[60] = 0;
    f.clipped = true;
    f.peakCount = 2;
    f.peaks[1].dbfs = 0;
    loud.ingest(f);
    const auto full = render(loud);
    assert(pixelAt(full, 37 + 140 - 3, 51) == ui::Classic.text);     // Chevron arm.
    assert(pixelAt(full, 37 + 60 - 2, 51) == ui::Classic.secondary); // Crossbar of the T.
    for (int x : {37 + 60, 37 + 140})
        for (int dx = -3; dx <= 3; ++dx)
            for (int row = 48; row < 50; ++row)
                assert(pixelAt(full, x + dx, row) == ui::Classic.background);
}
void isoMarkerAndFrozenFault() {
    SpectrumUi s;
    auto burst = signal(6, 12);
    burst.clipped = true;
    s.ingest(burst);
    s.touch(105, 226); // ISO
    s.touch(40, 100);  // Pixel 5 combines columns 5 and 6. Only 6 contains the peak.
    s.touch(195, 226);
    s.setStatus("CAPTURE FAILED", SpectrumReceiver::Retrying);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto frame = render(s, daylight);
        expectMeasurement(frame, "MARK", "2402.469", "-9", p);
        expectActivity(frame, "FROZEN", ui::theme::ActivityMark::Paused, p);
        expectLabel(frame, 286, 39, "CLIP", p.onAccent, p.accent);
        expectMessage(frame, 185, "CAPTURE FAILED", p);
    }
}
void inspectFrozenWaterfall() {
    SpectrumUi s;
    for (int i = 0; i < 40; ++i) {
        auto f = signal(100 + i, i);
        f.binInColumn[100 + i] = 1;
        if (i == 38) {
            f.clipped = true;
            f.medianDbfs = -93.7f;
            s.markGap();
        }
        s.ingest(f);
    }
    s.touch(195, 226); // Freeze the ring after wraparound.
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto newest = render(s, daylight);
        expectMeasurement(newest, "PEAK", "2412.859", "-8.7", p);
        expectLabel(newest, 8, 177, "LATEST", p.text, p.panel);
        expectLabel(newest, 8, 187, "AGC G39", p.secondary, p.panel);
        expectLabel(newest, 87, 177, "MED -100.0 dBFS", p.secondary, p.background);
        expectLabel(newest, 87, 187, "+91 dB VS MED", p.text, p.background);
        s.touch(275, 192); // NEWER is disabled on the latest burst.
        assert(render(s, daylight) == newest);
        s.touch(195, 192); // Step directly from the automatic peak readout.
        const auto previous = render(s, daylight);
        expectMeasurement(previous, "PEAK", "2412.781", "-8.7", p);
        expectLabel(previous, 8, 177, "1 BURST AGO", p.text, p.panel);
        expectLabel(previous, 8, 187, "AGC G38", p.secondary, p.panel);
        expectLabel(previous, 286, 39, "CLIP", p.onAccent, p.accent);
        expectLabel(previous, 269, 163, "LATEST", p.text, p.panel);
        assert(pixelAt(previous, 294, 115) == p.text);
        s.touch(275, 192);
        assert(render(s, daylight) == newest);
        for (int step = 0; step < 31; ++step) s.touch(195, 192);
        const auto oldest = render(s, daylight);
        expectLabel(oldest, 8, 177, "31 BURSTS AGO", p.text, p.panel);
        s.touch(250, 166); // The measurement beside LATEST keeps the selected burst.
        assert(render(s, daylight) == oldest);
        s.touch(275, 166);
        assert(s.frozen() && render(s, daylight) == newest);
        for (int y = 159; y < 175; ++y)
            for (int x = 259; x < 315; ++x) assert(pixelAt(newest, x, y) == p.panel);
    }
    s.touch(37 + 138, 115); // Pick the spike one burst before the newest.
    const auto& p = ui::Classic;
    const auto earlier = render(s);
    expectMeasurement(earlier, "MARK", "2412.820", "-9", p);
    expectLabel(earlier, 266, 163, "AUTO PK", p.text, p.panel);
    // Both readout rows end left of the history steps, which start at x=176.
    expectLabel(earlier, 8, 177, "1 BURST AGO", p.text, p.panel);
    expectLabel(earlier, 8, 187, "AGC G38", p.secondary, p.panel);
    expectLabel(earlier, 87, 177, "MED -93.7 dBFS", p.secondary);
    expectLabel(earlier, 87, 187, "+85 dB VS MED", p.text);
    expectLabel(earlier, 286, 39, "CLIP", p.onAccent, p.accent);
    assert(earlier[1 + 31 + 115 * ui::Width] == p.text);
    assert(earlier[1 + 294 + 115 * ui::Width] == p.text);
    s.touch(120, 165); // Reading the frequency, median or gain must preserve this burst.
    s.touch(280, 178);
    s.touch(30, 192);
    assert(render(s) == earlier);
    s.setStatus("CAPTURE FAILED", SpectrumReceiver::Retrying);
    const auto fault = render(s);
    expectLabel(fault, 8, 177, "1 BURST AGO", p.text, p.panel);
    expectLabel(fault, 87, 177, "AGC G38", p.secondary);
    expectMessage(fault, 185, "CAPTURE FAILED", p);
    s.touch(275, 192); // The fault strip replaces the history controls.
    assert(render(s) == fault);
    s.setStatus(nullptr);
    s.touch(195, 192); // Step back through the gap, counting observed bursts only.
    auto older = render(s);
    expectMeasurement(older, "MARK", "2412.781", "-100", p);
    expectLabel(older, 8, 177, "2 BURSTS AGO", p.text, p.panel);
    s.touch(275, 192);
    assert(render(s) == earlier);
    s.touch(37 + 138, 70); // A trace tap stays on the displayed burst.
    assert(render(s) == earlier);
    s.touch(37 + 108, 145);
    s.touch(195, 192); // Already at the oldest retained burst.
    expectLabel(render(s), 8, 177, "31 BURSTS AGO", p.text, p.panel);
    s.touch(275, 166); // AUTO PK restores the newest trace and metadata.
    const auto newest = render(s);
    expectMeasurement(newest, "PEAK", "2412.859", "-8.7", p);
    s.touch(37 + 138, 115);
    s.touch(105, 226); // ISO shows its front ridge.
    expectLabel(render(s), 8, 177, "LATEST", p.text);
    expectLabel(render(s), 113, 177, "MED -100.0 dBFS", p.secondary);
    expectLabel(render(s), 113, 187, "+0 dB VS MED", p.text);
    s.touch(105, 226);
    s.touch(37 + 138, 115);
    s.touch(195, 226); // Live marker tracks this frequency on new bursts.
    expectLabel(render(s), 8, 177, "LATEST", p.text);
    s.ingest(signal(138, 77));
    expectMeasurement(render(s), "MARK", "2412.781", "-9", p);

    SpectrumUi partial;
    partial.ingest(signal(90, 14));
    const auto live = render(partial);
    for (int y : {109, 113, 115, 145, 146}) {
        partial.touch(37 + 80, y); // Gutter, empty history, or frequency ruler.
        assert(render(partial) == live);
    }
    partial.touch(37 + 80, 114);
    expectMeasurement(render(partial), "MARK", "2408.250", "-100", p);
    partial.touch(275, 166);
    partial.touch(195, 226);
    const auto untouched = render(partial);
    partial.touch(37 + 80, 115); // Empty history rows have no measurements.
    assert(render(partial) == untouched);
}
void peakAtPeriodicBoundary() {
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        SpectrumUi s;
        auto f = signal(0, 15);
        f.peakOffsetHz = 255.8f * f.binHz; // Interpolated left of shifted bin zero.
        f.dbfs[255] = -30;
        f.peakCount = 2;
        f.peaks[0] = {f.peakOffsetHz, f.peakDbfs};
        f.peaks[1] = {254.f * f.binHz, -30.f};
        s.ingest(f);
        const auto trace = render(s, daylight);
        assert(pixelAt(trace, 37, 55) == p.text && pixelAt(trace, 40, 52) == p.text);
        assert(pixelAt(trace, 290, 64) == p.secondary); // Secondary peak at the opposite edge.
        for (int y = 51; y <= 108; ++y)
            for (int edge : {36, 293}) assert(pixelAt(trace, edge, y) == p.edge);
    }
}
void markerPlotBounds() {
    for (bool daylight : {false, true}) {
        SpectrumUi s;
        auto burst = signal(0, 12);
        burst.dbfs[0] = 0;
        s.ingest(burst);
        s.touch(185, 220); // Freeze the only populated row.
        const auto plain = render(s, daylight);
        s.touch(37, 114);
        const auto marked = render(s, daylight);
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        assert(pixelAt(marked, 39, 114) == p.text);
        assert(pixelAt(marked, 39, 52) == p.text); // Inside the full-scale marker.
        for (int y = 48; y <= 149; ++y)
            for (int x = 33; x <= 40; ++x)
                if (y < 51 || x < 37 || (y > 108 && y != 114))
                    assert(pixelAt(marked, x, y) == pixelAt(plain, x, y));

        s.touch(185, 220);
        for (int i = 1; i < 32; ++i) s.ingest(burst);
        s.touch(185, 220);
        s.touch(275, 166); // Auto peak.
        const auto latest = render(s, daylight);
        s.touch(292, 145); // Oldest burst, lowest level, last column.
        const auto oldest = render(s, daylight);
        assert(pixelAt(oldest, 290, 145) == p.text);
        for (int y = 146; y <= 149; ++y)
            for (int x = 288; x < 296; ++x)
                assert(pixelAt(oldest, x, y) == pixelAt(latest, x, y));
    }
}
void singleShot() {
    SpectrumUi s;
    const auto& p = ui::Classic;
    s.ingest(signal(100, 11)); // Already above threshold before arming.
    s.touch(30, 220);
    assert(s.touch(150, 220) == SpectrumAction::None && s.triggerDbfs() == -60);
    s.touch(270, 220);
    s.touch(270, 220); // Last column of MAX, beside ARM.
    assert(!s.triggerArmed());
    s.touch(271, 220);
    assert(s.triggerArmed() && !s.frozen());
    auto burst = signal(170, 22);
    burst.hasPeak = false;
    s.ingest(burst);
    assert(s.triggerArmed());
    s.setStatus("MISSED CAPTURE", SpectrumReceiver::Retrying);
    assert(s.triggerArmed());
    burst.hasPeak = true;
    burst.peakDbfs = -60.01f;
    burst.dbfs[170] = -60;
    s.ingest(burst); // The rounded column alone would fire too early.
    assert(s.triggerArmed());
    burst.peakDbfs = -60;
    s.ingest(burst);
    assert(s.frozen() && !s.triggerArmed());
    const auto hit = render(s);
    expectActivity(hit, "TRIGGERED", ui::theme::ActivityMark::Paused, p);
    expectMeasurement(hit, "PEAK", "2415.281", "-60.0", p);
    s.ingest(signal(80, 33));
    assert(render(s) == hit);
    s.touch(195, 192); // Step back from the trigger hit in automatic peak mode.
    s.touch(195, 192); // This captured burst had no measurable peak.
    const auto quiet = render(s);
    expectEmpty(quiet, "NO MEASURABLE PEAK", p);
    expectLabel(quiet, 8, 177, "2 BURSTS AGO", p.text, p.panel);
    expectLabel(quiet, 87, 177, "MED -100.0 dBFS", p.secondary);
    for (int y = 187; y < 195; ++y)
        for (int x = 87; x < 176; ++x) assert(pixelAt(quiet, x, y) == p.background);
    s.touch(275, 192);
    s.touch(275, 192);
    assert(render(s) == hit);
    s.touch(170, 115);
    expectLabel(render(s), 8, 177, "1 BURST AGO", p.text, p.panel);
    s.touch(295, 220); // Rearm from history, retaining the gap after the hit.
    assert(s.triggerArmed() && !s.frozen());
    burst.peakDbfs = -61;
    s.ingest(burst);
    const auto resumed = render(s);
    assert(resumed[1 + 31 + 114 * ui::Width] == p.text);
    s.touch(295, 220); // Disarm without freezing.
    assert(!s.triggerArmed() && !s.frozen());
    s.ingest(signal(170, 22));
    assert(!s.frozen());

    s.touch(295, 220);
    s.touch(180, 220); // Manual freeze cancels the pending trigger.
    assert(s.frozen() && !s.triggerArmed());
    s.touch(180, 220);
    assert(!s.frozen() && !s.triggerArmed());
    s.touch(295, 220);
    s.touch(30, 220);
    assert(s.touch(280, 70) == SpectrumAction::Reconfigure);
    assert(!s.triggerArmed() && !s.frozen() && s.triggerDbfs() == -60);
    s.setTuneFailed();
    const char* retry = "TUNE FAILED / CHANGE CENTRE FREQUENCY TO RETRY";
    expectMessage(render(s), 38, retry);
    s.touch(270, 220);
    expectMessage(render(s), 185, retry);
    s.touch(295, 220);
    assert(!s.triggerArmed()); // No working acquisition on this tuning.
    s.setNotice("WARDRIVE BOOT FAILED");
    expectMessage(render(s), 185, "WARDRIVE BOOT FAILED");
    s.touch(30, 220);
    expectMessage(render(s), 38, "WARDRIVE BOOT FAILED");
    for (int threshold : {-50, -40, -30, -20, -10, 0}) {
        assert(s.touch(150, 220) == SpectrumAction::None);
        assert(s.triggerDbfs() == threshold);
    }
    s.touch(270, 220);
    s.touch(295, 220); // With threshold off, MAX HOLD covers this column again.
    assert(!s.triggerArmed());
}
void sweepPeakDrillDown(bool highBand) {
    SpectrumUi s;
    s.setGainMax(48);
    s.touch(30, 220); // Set the narrowest detail span and a non-default profile.
    for (int i = 0; i < 3; ++i) s.touch(45, 142);
    s.touch(140, 142);
    s.touch(245, 142);
    s.touch(30, 180);
    s.touch(280, 180);
    s.touch(150, 220);
    s.touch(280, 220);
    s.ingest(signal(128, 1));
    s.touch(105, 220); // ISO, already armed when entering the sweep.
    s.touch(295, 220);
    assert(s.triggerArmed());

    assert(s.touch(210, 15) == SpectrumAction::Reconfigure && s.sweeping());
    assert(!s.triggerArmed() && !s.frozen() && s.sweep().lowMHz() == 2400);
    if (highBand) assert(s.touch(120, 220) == SpectrumAction::Reconfigure);
    assert(s.sweep().lowMHz() == (highBand ? 5150 : 2400));
    assert(s.touch(highBand ? 120 : 40, 220) == SpectrumAction::None); // Current band.
    // The selected band has no divider beside its tab. Two plain cells keep theirs.
    const auto rail = render(s);
    assert(pixelAt(rail, 84, 220) == ui::Classic.panel && pixelAt(rail, 240, 220) == ui::Classic.edge);
    assert(pixelAt(rail, 160, 220) == ui::Classic.background); // Gutter after the band pair.
    assert(s.touch(100, 80) == SpectrumAction::None); // Waiting for the first dwell.
    assert(pickMode(s, WardriveRowY) == SpectrumAction::Exit && s.sweeping());
    const int center = s.sweep().centerMHz();
    spectrum::Sweep::Dwell dwell{};
    dwell[32] = 0.125f; // -9 dBFS, exactly 1.25 MHz above the sweep dwell's LO.
    dwell[dwell.size() - 64] = 0.12f; // A weaker peak to its left rounds to the same level.
    s.finishSweepDwell(&dwell, 1000);
    s.touch(200, 220);
    assert(s.frozen());
    const auto paused = render(s);
    s.finishSweepDwell(nullptr, 1010);
    assert(render(s) == paused);
    s.touch(200, 220);
    assert(!s.frozen());
    assert(s.touch(292, 130) == SpectrumAction::None); // Unmeasured far end of this pass.
    s.finishSweepDwell(nullptr, 1020);
    expectMessage(render(s), 185, "MISSED DWELL");

    const int offsetKHz = (center - s.sweep().lowMHz()) * 1000 + 1250;
    const int peak = offsetKHz * spectrum::Columns / ((s.sweep().highMHz() - s.sweep().lowMHz()) * 1000);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto view = render(s, daylight);
        assert(view[1 + 37 + peak + 144 * ui::Width] == p.secondary); // Measured strip.
        assert(view[1 + 292 + 144 * ui::Width] == p.edge);
        char frequency[16];
        std::snprintf(frequency, sizeof(frequency), "%d.250", center + 1);
        expectMeasurement(view, "PEAK", frequency, "-9", p);
    }
    assert(s.touch(37 + peak + 1, 88) == SpectrumAction::Reconfigure);
    assert(!s.sweeping() && !s.frozen() && !s.triggerArmed());
    const auto& settings = s.settings();
    assert(settings.centerMHz == center); // Selected bin resolves to center+1.250 MHz.
    assert(settings.rateMHz == 4 && settings.fftSize == 1024 && settings.filterMHz == 11);
    assert(!settings.autoGain && settings.gainIndex == 1 && s.triggerDbfs() == -60);
    s.setStatus(nullptr); // Tuned but still awaiting its first burst.
    expectEmpty(render(s), "WAITING FOR FIRST I/Q BURST", ui::Classic);
    s.touch(185, 220);
    s.touch(195, 192); // No history controls or rows yet. Keep the selected live marker.
    s.touch(185, 220);
    s.ingest(signal(208, 1)); // Marker at +1.25 MHz in the narrow detail span.
    char frequency[16];
    std::snprintf(frequency, sizeof(frequency), "%d.250", center + 1);
    expectMeasurement(render(s), "MARK", frequency, "-9", ui::Classic);

    assert(s.touch(210, 15) == SpectrumAction::Reconfigure);
    assert(s.sweep().passes() == 0 && s.sweep().dwellIndex() == 0);
    assert(s.sweep().lowMHz() == (highBand ? 5150 : 2400));
    assert(s.touch(280, 220) == SpectrumAction::Reconfigure);
    assert(!s.sweeping() && s.settings().centerMHz == center);
}
void sweepPeakAtPlotEdge() {
    SpectrumUi s;
    s.touch(210, 15);
    spectrum::Sweep::Dwell dwell{};
    const auto empty = render(s);
    dwell[dwell.size() - 128] = 1.f; // -5 MHz from the first LO, at the lower band limit.
    s.finishSweepDwell(&dwell, 1000);
    // A full-scale peak keeps its chevron inside the frame, so nothing reaches the legend row.
    const auto view = render(s);
    assert(pixelAt(view, 40, 51) == ui::Classic.text);
    for (int x = 34; x < 37; ++x)
        for (int y = 50; y <= 56; ++y) assert(pixelAt(view, x, y) == pixelAt(empty, x, y));
    for (int x = 34; x <= 43; ++x)
        for (int y = 36; y < 50; ++y) assert(pixelAt(view, x, y) == pixelAt(empty, x, y));
    for (int y : {46, 47, 145, 146}) {
        assert(s.touch(37, y) == SpectrumAction::None && s.sweeping());
    }
    assert(s.touch(34, 51) == SpectrumAction::Reconfigure); // Touch tolerance at the lower band limit.
    assert(!s.sweeping() && s.settings().centerMHz == 2401);
}
void sweepHeatCoverage() {
    SpectrumUi empty, sampled;
    empty.touch(210, 15);
    sampled.touch(210, 15);
    spectrum::Sweep::Dwell dwell;
    dwell.fill(0.1f); // Two measured regions at -10 dBFS with a gap between them.
    sampled.finishSweepDwell(&dwell, 10);
    sampled.finishSweepDwell(nullptr, 20);
    sampled.finishSweepDwell(nullptr, 30);
    sampled.finishSweepDwell(&dwell, 40);
    assert(sampled.sweep().column(20).frequencyKHz && !sampled.sweep().column(40).frequencyKHz);
    assert(sampled.sweep().column(60).frequencyKHz);
    for (bool daylight : {false, true}) {
        const auto blank = render(empty, daylight);
        const auto view = render(sampled, daylight);
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        for (int col : {20, 60}) {
            const int x = 37 + col;
            assert(pixelAt(view, x, 82) != pixelAt(blank, x, 82));
            assert(pixelAt(view, x, 120) != pixelAt(blank, x, 120));
            assert(pixelAt(view, x, 82) != pixelAt(view, x, 120));
        }
        for (int col = 0; col < spectrum::Columns; ++col) {
            const bool measured = sampled.sweep().column(col).frequencyKHz != 0;
            const int x = 37 + col;
            assert(pixelAt(view, x, 141) == p.background && pixelAt(view, x, 145) == p.background);
            for (int y = 142; y <= 144; ++y)
                assert(pixelAt(view, x, y) == (measured ? p.secondary : p.edge));
            if (measured) continue;
            for (int y = 64; y < 139; ++y)
                assert(pixelAt(view, x, y) == pixelAt(blank, x, y));
        }
    }
}
void sweepHeadFollowsAcquisition() {
    constexpr int plotX = 37;
    for (bool high : {false, true}) {
        SpectrumUi s;
        s.touch(210, 15);
        if (high) s.touch(120, 220);
        spectrum::Sweep::Dwell dwell;
        dwell.fill(0.000001f);
        const auto& sweep = s.sweep();
        const auto checkFlag = [&](bool visible) {
            const int head = plotX + sweep.scanFrontColumn();
            for (bool daylight : {false, true}) {
                const auto accent = (daylight ? ui::Daylight : ui::Classic).accent;
                const auto live = render(s, daylight);
                s.setReducedMotion(true);
                const auto still = render(s, daylight);
                s.setReducedMotion(false);
                int widths[3]{};
                for (int y = 0; y < ui::Height; ++y) {
                    for (int x = 0; x < ui::Width; ++x) {
                        if (y >= 48 && y <= 50 && x >= plotX && x < plotX + spectrum::Columns)
                            assert(pixelAt(still, x, y) != accent);
                        if (pixelAt(live, x, y) == pixelAt(still, x, y)) continue;
                        // Only the flag may change. The trace, coverage and readouts stay identical.
                        assert(visible && y >= 48 && y <= 50);
                        assert(x >= std::max(plotX, head - 8) && x <= head);
                        assert(pixelAt(live, x, y) == accent);
                        ++widths[y - 48];
                    }
                }
                if (visible) {
                    for (int y = 48; y <= 50; ++y) assert(pixelAt(live, head, y) == accent);
                    assert(widths[0] < widths[1] && widths[1] == widths[2]); // Raised leading tip.
                    if (sweep.scanFrontColumn() < 8) assert(pixelAt(live, plotX, 50) == accent);
                }
            }
        };
        checkFlag(false);
        while (!sweep.passes()) s.finishSweepDwell(&dwell, (sweep.dwellIndex() + 1) * 30);
        assert(sweep.scanFrontColumn() == spectrum::Columns - 1);
        checkFlag(true);
        s.finishSweepDwell(nullptr, 30); // New pass starts even if the receiver misses.
        checkFlag(true);
        const int missedX = plotX + sweep.scanFrontColumn();
        for (bool daylight : {false, true}) {
            const auto view = render(s, daylight);
            const auto& p = daylight ? ui::Daylight : ui::Classic;
            assert(pixelAt(view, missedX, 143) == p.edge);
            assert(pixelAt(view, missedX + 1, 143) == p.secondary);
            assert(pixelAt(view, 292, 143) == p.secondary);
            expectEmpty(view, "NO MEASURABLE PEAK", p); // Prior flat trace is still on the plot.
        }
        dwell.fill(1.0f); // Full-scale data reaches the frame below the flag.
        s.finishSweepDwell(&dwell, 60);
        assert(plotX + sweep.scanFrontColumn() > missedX);
        checkFlag(true);
        s.touch(200, 220);
        s.finishSweepDwell(&dwell, 90);
        assert(s.frozen() && sweep.attemptedDwells() == 2);
        checkFlag(false);
        s.touch(200, 220);
        checkFlag(true);
    }
}
void sweepReplacesPreviousTrace() {
    using Dwell = spectrum::Sweep::Dwell;
    SpectrumUi s;
    s.touch(210, 15);
    Dwell dwell;
    const int count = s.sweep().dwellCount();
    for (int i = 1; i <= count; ++i) {
        dwell.fill(0.01f); // Flat -20 dBFS between two distinct peaks.
        if (i == 1) dwell[64] = 0.5f;       // 2407.500 MHz, -3 dBFS.
        if (i == count) dwell[32] = 0.25f;  // 2479.250 MHz, -6 dBFS.
        s.finishSweepDwell(&dwell, i * 30);
    }
    expectMeasurement(render(s), "PEAK", "2407.500", "-3", ui::Classic);

    dwell.fill(0.000001f);
    dwell[64] = 0.0001f; // Same near peak at -40 dBFS, above a new -60 dBFS floor.
    s.finishSweepDwell(&dwell, 30);
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto mixed = render(s, daylight);
        expectMeasurement(mixed, "PREV", "2479.250", "-6", p);
        // Check the contours and the heat fill on both sides, away from the head.
        constexpr int nearX = 37 + 6, farX = 37 + 211;
        assert(pixelAt(mixed, nearX, 110) == p.text && pixelAt(mixed, farX, 71) == p.text);
        assert(pixelAt(mixed, nearX, 90) != pixelAt(mixed, 300, 90));
        assert(pixelAt(mixed, farX, 90) == pixelAt(mixed, 300, 90));
        for (int x : {nearX, farX}) {
            assert(pixelAt(mixed, x, 125) == pixelAt(mixed, 300, 125));
            assert(pixelAt(mixed, x, 143) == p.secondary);
        }
    }
    // Both peaks on this frame open the trace at their measured frequency.
    for (auto [column, center] : {std::pair{23, 2407}, std::pair{244, 2478}}) {
        SpectrumUi detail = s;
        detail.touch(200, 220);
        assert(detail.frozen());
        detail.finishSweepDwell(nullptr, 60);
        assert(detail.touch(37 + column, 90) == SpectrumAction::Reconfigure);
        assert(!detail.sweeping() && detail.settings().centerMHz == center);
    }
    for (int i = 2; i <= count; ++i) s.finishSweepDwell(nullptr, i * 30);
    const auto complete = render(s);
    expectMeasurement(complete, "PEAK", "2407.500", "-40", ui::Classic);
    assert(pixelAt(complete, 37 + 244, 143) == ui::Classic.edge);
    assert(s.touch(37 + 244, 90) == SpectrumAction::None && s.sweeping());
}
void shownTimeFollowsVisiblePass() {
    SpectrumUi s;
    s.touch(210, 15);
    s.touch(120, 220);
    const auto expectPass = [&](const char* kind, const char* number, const char* count, const char* elapsed) {
        for (const bool daylight : {false, true}) {
            const auto& p = daylight ? ui::Daylight : ui::Classic;
            const auto view = render(s, daylight);
            expectLabel(view, 8, 177, kind, p.secondary, p.panel);
            expectLabel(view, 14 + int(std::strlen(kind)) * 6, 177, number, p.text, p.panel);
            expectLabel(view, 144, 177, "DWELLS", p.secondary, p.panel);
            expectLabel(view, 228 - int(std::strlen(count)) * 6, 177, count, p.text, p.panel);
            expectLabel(view, 312 - int(std::strlen(elapsed)) * 6, 177, elapsed, p.text, p.panel);
            for (const int divider : {138, 232}) assert(pixelAt(view, divider, 181) == p.edge);
        }
    };
    spectrum::Sweep::Dwell dwell{};
    expectPass("PARTIAL PASS", "1", "0/124", "0.00 s");
    s.finishSweepDwell(&dwell, 30);
    expectPass("PARTIAL PASS", "1", "1/124", "0.03 s");
    s.finishSweepDwell(nullptr, 60);
    expectPass("PARTIAL PASS", "1", "1/124", "0.06 s");
    for (int i = 3; i <= 124; ++i) s.finishSweepDwell(&dwell, i * 30);
    expectPass("SHOWN PASS", "1", "123/124", "3.72 s");
    s.finishSweepDwell(&dwell, 60);
    expectPass("PARTIAL PASS", "2", "1/124", "0.06 s");
    for (int i = 2; i <= 124; ++i) s.finishSweepDwell(&dwell, i * 60);
    expectPass("SHOWN PASS", "2", "124/124", "7.44 s");
    s.touch(40, 220);
    s.touch(120, 220);
    s.finishSweepDwell(&dwell, UINT64_MAX);
    expectPass("PARTIAL PASS", "1", "1/124", "1.8447e+16 s");
}
void emptyAndHeldReadouts() {
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        SpectrumUi s;
        s.touch(185, 220);
        expectEmpty(render(s, daylight), "RESUME TO CAPTURE A BURST", p);
        s.touch(185, 220);
        s.ingest(signal(160, 12));
        s.setStatus("MISSED CAPTURE / RETRYING", SpectrumReceiver::Retrying);
        const auto last = render(s, daylight);
        expectActivity(last, "RETRYING", ui::theme::ActivityMark::Idle, p);
        expectLabel(last, 209, 39, "LAST BURST", p.secondary, p.panel);
        expectMessage(last, 185, "MISSED CAPTURE / RETRYING", p);
        s.ingest(signal(161, 12));
        expectActivity(render(s, daylight), "LIVE BURSTS", ui::theme::ActivityMark::Running, p);

        s.touch(210, 15);
        for (bool high : {false, true}) {
            if (high) s.touch(120, 220);
            auto sweep = render(s, daylight);
            expectEmpty(sweep, "WAITING FOR FIRST DWELL", p);
            expectLabel(sweep, 135, 150, high ? "5522.5 MHz" : "2441.5 MHz", p.text, p.background);
            s.touch(200, 220);
            sweep = render(s, daylight);
            expectEmpty(sweep, "NO DWELLS CAPTURED", p);
            expectLabel(sweep, 8, 187, "RESUME TO COLLECT DWELLS", p.muted, p.background);
            s.touch(200, 220);
            s.finishSweepDwell(nullptr, 40);
            sweep = render(s, daylight);
            expectEmpty(sweep, "NO DWELLS CAPTURED", p);
            expectMessage(sweep, 185, "MISSED DWELL", p);
            expectActivity(sweep, "SWEEPING", ui::theme::ActivityMark::Running, p);
            spectrum::Sweep::Dwell silence{};
            s.finishSweepDwell(&silence, 80);
            sweep = render(s, daylight);
            expectEmpty(sweep, "NO MEASURABLE PEAK", p);
            for (int y = 187; y < 195; ++y)
                for (int x = 8; x < 312; ++x)
                    assert(sweep[1 + x + y * ui::Width] == p.background);
        }
    }
}
// One key in the header's corner leads to Wardrive and Vision from every view. RECON and
// I/Q VISION, which stood in the header, are rows of its sheet.
// The frequency axis: a ruler under the plot with a long tick at each end and in the
// middle, and a label under each of the three. One clear row separates a tick from its
// label, and another the label from the readout strip, on the trace, the ridges and the sweep.
void axisLabels() {
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto clearRows = [&](const Pixels& frame) {
            for (int x = 0; x < ui::Width; ++x)
                assert(pixelAt(frame, x, 149) == p.background && pixelAt(frame, x, 157) == p.background);
            assert(pixelAt(frame, 164, 158) == p.panel); // the readout strip begins on the next row
        };
        SpectrumUi s;
        s.ingest(signal(138, 77));
        auto frame = render(s, daylight);
        for (int tick : {37, 164, 292}) assert(pixelAt(frame, tick, 148) == p.secondary);
        assert(pixelAt(frame, 68, 147) == p.secondary && pixelAt(frame, 68, 148) == p.background); // a short tick
        expectLabel(frame, 25, 150, "2402", p.secondary, p.background);
        expectLabel(frame, 140, 150, "2412 MHz", p.text, p.background);
        expectLabel(frame, 280, 150, "2422", p.secondary, p.background);
        clearRows(frame);
        s.touch(105, 226); // ISO
        frame = render(s, daylight);
        expectLabel(frame, 119, 150, "2412 MHz", p.text, p.background);
        clearRows(frame);
        s.touch(210, 15); // 2.4 GHz sweep
        frame = render(s, daylight);
        expectLabel(frame, 25, 150, "2400", p.secondary, p.background);
        expectLabel(frame, 280, 150, "2483", p.secondary, p.background);
        clearRows(frame);
        // The coverage strip ends a row above the ruler, and starts a row under the frame.
        // The ruler's end tick is secondary; the line between ticks is the edge.
        assert(pixelAt(frame, 37, 140) == p.edge);
        assert(pixelAt(frame, 37, 141) == p.background && pixelAt(frame, 40, 145) == p.background);
        assert(pixelAt(frame, 37, 146) == p.secondary && pixelAt(frame, 40, 146) == p.edge);
    }
}
void modeSheet() {
    using ui::ModeMenu;
    using ui::ModeRow;
    SpectrumUi viewer;
    assert(viewer.touch(KeyX, KeyY) == SpectrumAction::None);
    assert(viewer.touch(ModeRowX, FpvRowY) == SpectrumAction::None && viewer.choosingMode());
    viewer.setFpvInstalled(true);
    assert(viewer.touch(ModeRowX, FpvRowY) == SpectrumAction::OpenFpv && !viewer.choosingMode());
    const auto same = [](const Pixels& a, const Pixels& b, int x, int y, int w, int h) {
        for (int py = y; py < y + h; ++py)
            for (int px = x; px < x + w; ++px)
                if (pixelAt(a, px, py) != pixelAt(b, px, py)) return false;
        return true;
    };
    // The views in the order a tap reaches them, and where Vision would plot from each.
    enum View { Trace, Iso, Setup, Sweep24, Sweep5 };
    const auto open = [](SpectrumUi& s, View view) {
        if (view == Iso) s.touch(105, 226);
        if (view == Setup) s.touch(32, 220);
        if (view == Sweep24 || view == Sweep5) assert(s.touch(210, 15) == SpectrumAction::Reconfigure);
        if (view == Sweep5) assert(s.touch(120, 220) == SpectrumAction::Reconfigure);
    };
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        for (View view : {Trace, Iso, Setup, Sweep24, Sweep5}) {
            SpectrumUi s;
            s.setGainMax(48);
            s.ingest(signal(128, 45));
            open(s, view);
            const bool sweeping = view == Sweep24 || view == Sweep5;
            assert(s.sweeping() == sweeping);
            const Pixels plain = render(s, daylight);
            // The shared MODE key occupies the right corner of the instrument header.
            Pixels expected{};
            ui::Canvas reference(expected.data() + 1);
            reference.setDaylight(daylight);
            reference.fillRect(0, 0, ui::Width, 36, p.panel);
            reference.fillRect(0, 35, ui::Width, 1, p.edge);
            ModeMenu{ModeMenu::Place::Header}.drawKey(reference);
            assert(same(plain, expected, 271, 0, 49, 36));
            if (!sweeping) {
                // SWEEP stands beside it, four columns off, and nothing else is in the
                // header's right half but the battery readout.
                ui::theme::drawControlSurface(reference, 205, 4, 63, 27, true, false);
                reference.text(216, 14, "SWEEP", p.text);
                ui::theme::drawChevron(reference, 251, 13, p.secondary);
                assert(same(plain, expected, 179, 0, 141, 36));
            }
            if (view == Trace || view == Iso) {
                // The header's left end is two readings: the capture settings over the frequency.
                reference.text(8, 5, "20 MS/s  FFT 512", p.muted);
                ui::theme::drawHeading(reference, "2412 MHz", 18);
                assert(same(plain, expected, 0, 0, 108, 36));
                assert(s.touch(52, 18) == SpectrumAction::None && s.touch(9, 5) == SpectrumAction::None);
            }

            assert(!s.choosingMode());
            assert(s.touch(KeyX, KeyY) == SpectrumAction::None && s.choosingMode());
            const Pixels raised = render(s, daylight);
            {
                // The frame is the view as it stands, with the sheet drawn over it.
                Pixels page = plain;
                ui::Canvas under(page.data() + 1);
                under.setDaylight(daylight);
                const ModeRow rows[ui::ModeCount] = {{"RESTART INTO THE SURVEY"},
                                                     {view == Sweep5 ? "PLOT 5180 MHz AS YOU MOVE" : "PLOT 2412 MHz AS YOU MOVE"},
                                                     {"SWEEPS AND TRACES THE BAND"}, ui::fpvModeRow(false)};
                ModeMenu sheet(ModeMenu::Place::Header);
                assert(sheet.touch(KeyX, KeyY, ui::Mode::Spectrum, rows) == ModeMenu::Pick::Taken);
                sheet.render(under, ui::Mode::Spectrum, rows);
                assert(raised == page && raised != plain);
                assert(pixelAt(raised, 12, SpectrumRowY) == p.accent && pixelAt(raised, 12, WardriveRowY) == p.panel);
                assert(pixelAt(raised, 12, VisionRowY) == p.panel && pixelAt(raised, 276, KeyY) == p.accent);
            }
            // Nothing else answers: SWEEP and the readings above the sheet, the rail under
            // it, or its margins and gaps.
            for (auto [x, y] : std::initializer_list<std::pair<int, int>>{
                     {230, 15}, {52, 18}, {130, 20}, {160, 60}, {20, 237}, {120, 237}, {200, 237}, {300, 237},
                     {160, 129}, {4, 150}, {160, 164}, {160, 199}}) {
                assert(s.touch(x, y) == SpectrumAction::None && s.choosingMode());
            }
            assert(s.sweeping() == sweeping && !s.frozen() && render(s, daylight) == raised);
            // The filled row changes nothing and gives the view back as it was.
            assert(s.touch(ModeRowX, SpectrumRowY) == SpectrumAction::None && !s.choosingMode());
            assert(render(s, daylight) == plain);
            // So does a second tap on the key.
            s.touch(KeyX, KeyY);
            assert(s.touch(KeyX, KeyY) == SpectrumAction::None && !s.choosingMode());
            assert(render(s, daylight) == plain);
            // WARDRIVE asks the owner for the restart and leaves the view as it is.
            assert(pickMode(s, WardriveRowY) == SpectrumAction::Exit);
            assert(render(s, daylight) == plain);
            // VISION leaves setup and a sweep for the trace it plots from, at the frequency
            // its row named.
            assert(pickMode(s, VisionRowY) == SpectrumAction::OpenRaw);
            assert(!s.sweeping() && s.settings().centerMHz == (view == Sweep5 ? 5180 : 2412));
            const Pixels after = render(s, daylight);
            expectLabel(after, 8, 5, "20 MS/s  FFT 512", p.muted, p.panel);
        }
    }
    // A sweep opened from a trace in its own band plots where that trace was tuned. The
    // other band's sweep plots where that band was last traced.
    SpectrumUi s;
    assert(s.setInitialCenter(2437));
    s.touch(210, 15);
    const auto row = [&](const char* line) {
        if (!s.choosingMode()) s.touch(KeyX, KeyY);
        expectLabel(render(s), 18, 131 + 22, line, ui::Classic.secondary, ui::Classic.panel);
        s.touch(KeyX, KeyY);
    };
    row("PLOT 2437 MHz AS YOU MOVE");
    s.touch(120, 220); // 5 GHz
    row("PLOT 5180 MHz AS YOU MOVE");
    assert(s.touch(280, 220) == SpectrumAction::Reconfigure && s.settings().centerMHz == 5180); // TRACE
    row("PLOT 5180 MHz AS YOU MOVE");
    s.touch(210, 15);
    s.touch(40, 220); // 2.4 GHz
    row("PLOT 2437 MHz AS YOU MOVE");
    assert(pickMode(s, VisionRowY) == SpectrumAction::OpenRaw && s.settings().centerMHz == 2437 && !s.sweeping());
    // A trace stepped off its band's last sweep is still the one its own band's sweep plots.
    SpectrumUi stepped;
    stepped.touch(32, 220); // RF setup
    assert(stepped.touch(280, 70) == SpectrumAction::Reconfigure && stepped.settings().centerMHz == 2417);
    stepped.touch(210, 15);
    assert(stepped.sweeping());
    stepped.touch(KeyX, KeyY);
    expectLabel(render(stepped), 18, 131 + 22, "PLOT 2417 MHz AS YOU MOVE", ui::Classic.secondary, ui::Classic.panel);
    assert(stepped.touch(ModeRowX, VisionRowY) == SpectrumAction::OpenRaw && stepped.settings().centerMHz == 2417);
    // The sheet is put away by nothing but its own taps: a burst arriving leaves it up.
    s.touch(KeyX, KeyY);
    s.ingest(signal(100, 30));
    assert(s.choosingMode());
}
} // namespace
int main() {
    {
        SpectrumUi tuned;
        assert(!tuned.setInitialCenter(2484) && !tuned.setInitialCenter(5000));
        assert(tuned.setInitialCenter(5825) && tuned.settings().centerMHz == 5825);
        // The frequency heading is a reading. Vision is reached from the mode sheet.
        assert(tuned.touch(52, 18) == SpectrumAction::None && !tuned.choosingMode());
        assert(pickMode(tuned, VisionRowY) == SpectrumAction::OpenRaw && tuned.settings().centerMHz == 5825);
    }
    modeSheet();
    batteryHeader();
    axisLabels();
    historyAndMarkers();
    waterfallScale();
    traceHeatFill();
    isoHoldAtLiveRidge();
    controlsAndErrorRecovery();
    rankedPeaks();
    isoMarkerAndFrozenFault();
    toolbarEdges();
    plotReadoutGroups();
    acquisitionStatus();
    freezeBetweenRetries();
    inspectFrozenWaterfall();
    peakAtPeriodicBoundary();
    markerPlotBounds();
    singleShot();
    sweepPeakDrillDown(false);
    sweepPeakDrillDown(true);
    sweepPeakAtPlotEdge();
    sweepHeatCoverage();
    sweepHeadFollowsAcquisition();
    sweepReplacesPreviousTrace();
    shownTimeFollowsVisiblePass();
    emptyAndHeldReadouts();
    std::cout << "Spectrum UI controls, markers, capture history, trigger, sweep and peak drill-down passed\n";
}
