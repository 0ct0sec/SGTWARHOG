#include "warhog/spectrum_ui.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <set>

using namespace warhog;
using ui::SpectrumAction;
using ui::SpectrumUi;

namespace {
using Pixels = std::array<uint16_t, ui::Width * ui::Height + 2>;
Pixels render(const SpectrumUi& screen, bool daylight = false) {
    Pixels pixels{};
    pixels.front() = pixels.back() = 0x1234;
    ui::Canvas c(pixels.data() + 1);
    c.setDaylight(daylight);
    screen.render(c);
    assert(pixels.front() == 0x1234 && pixels.back() == 0x1234);
    return pixels;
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
    f.hasPeak = true;
    f.gainIndex = uint8_t(gain);
    return f;
}
void historyAndMarkers() {
    SpectrumUi screen;
    const auto& p = ui::Classic;
    expectLabel(render(screen), 6, 162, "WAITING FOR FIRST I/Q BURST", p.secondary);
    for (int i = 0; i < 72; ++i) screen.ingest(signal(i, 21));
    auto first = render(screen);
    expectLabel(first, 6, 162, "PK 2407.547 MHz   -8.7 dBFS", p.text);
    // One row per newest-to-oldest burst, even after two complete ring wraps.
    for (int age = 0; age < 32; ++age) {
        const int bright = 37 + 71 - age;
        auto row = first.begin() + 1 + (114 + age) * ui::Width;
        assert(row[bright] != row[bright + 1]);
    }
    screen.touch(37, 80);
    expectLabel(render(screen), 6, 162, "M ~2402.020 MHz   -100 dBFS", p.text);
    screen.touch(290, 166);
    assert(render(screen) == first);
    screen.touch(195, 226);
    assert(screen.frozen());
    const auto frozen = render(screen);
    screen.ingest(signal(177, 39));
    assert(render(screen) == frozen);
    screen.setStatus("CAPTURE FAILED");
    expectMessage(render(screen), 185, "CAPTURE FAILED");
    screen.touch(195, 226);
    screen.ingest(signal(177, 39));
    assert(render(screen)[1 + 31 + 114 * ui::Width] == p.pig.gold);
    screen.touch(270, 226);
    screen.ingest(signal(191, 39));
    const auto held = render(screen);
    assert(held[1 + 37 + 177 + 57 * ui::Width] == p.pig.gold);
    screen.touch(105, 226);
    assert(render(screen) != held);
    assert(render(screen, true) != render(screen));
    assert(screen.touch(270, 12) == SpectrumAction::Exit);
}
void controlsAndErrorRecovery() {
    SpectrumUi s;
    assert(s.touch(253, 4) == SpectrumAction::Exit);
    s.touch(270, 212); // max hold active when opening settings
    s.ingest(signal(128, 45));
    s.setGainMax(48);
    s.touch(20, 212);
    assert(s.touch(257, 20) == SpectrumAction::Exit);
    assert(s.touch(280, 70) == SpectrumAction::Reconfigure);
    assert(s.settings().centerMHz == 2417);
    for (int i = 0; i < 32; ++i) s.touch(280, 70);
    assert(s.settings().centerMHz == 2483 && s.touch(280, 70) == SpectrumAction::None);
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
    assert(s.touch(280, 183) == SpectrumAction::Reconfigure);
    assert(s.settings().gainIndex == 47);
    s.setGainMax(40);
    assert(s.settings().gainIndex == 40);
    assert(s.touch(280, 183) == SpectrumAction::None);
    s.setStatus("INIT FAILED");
    s.touch(280, 70);
    expectMessage(render(s), 38, "INIT FAILED");
    s.touch(280, 220);
    const auto changed = render(s);
    expectLabel(changed, 6, 162, "WAITING FOR FIRST I/Q BURST", ui::Classic.secondary);
    expectMessage(changed, 185, "INIT FAILED");
}
// The plot toolbar sizes each button to its label. Drawing and touch share the edges.
void toolbarEdges() {
    SpectrumUi s;
    const auto plot = render(s);
    const auto& p = ui::Classic;
    for (int edge : {70, 140, 222}) {
        // One clear column either side of each seam, then the two button outlines.
        assert(plot[1 + edge - 1 + 220 * ui::Width] == p.background);
        assert(plot[1 + edge + 220 * ui::Width] == p.background);
        assert(plot[1 + edge - 2 + 220 * ui::Width] == p.edge);
        assert(plot[1 + edge + 1 + 220 * ui::Width] == p.edge);
    }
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
    s.touch(221, 239);
    assert(!s.frozen() && render(s) == plot);
    s.touch(222, 200); // max hold fills its button before any burst arrives
    const auto held = render(s);
    assert(held != plot && held[1 + 226 + 205 * ui::Width] == p.accent);
    s.touch(319, 239);
    assert(render(s) == plot);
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
    assert(marked[1 + 37 + 60 + y * ui::Width] == ui::Classic.pig.ice);
    f.peakCount = 0;
    s.ingest(f);
    assert(render(s)[1 + 37 + 60 + y * ui::Width] != ui::Classic.pig.ice);
}
void isoMarkerAndFrozenFault() {
    SpectrumUi s;
    auto burst = signal(6, 12);
    burst.clipped = true;
    s.ingest(burst);
    s.touch(105, 226); // ISO
    s.touch(40, 100);  // Pixel 5 combines columns 5 and 6. Only 6 contains the peak.
    s.touch(195, 226);
    s.setStatus("CAPTURE FAILED");
    for (bool daylight : {false, true}) {
        const auto& p = daylight ? ui::Daylight : ui::Classic;
        const auto frame = render(s, daylight);
        expectLabel(frame, 6, 162, "M ~2402.488 MHz   -9 dBFS", p.text, p.background);
        expectLabel(frame, 44, 39, "FROZEN", p.onAccent, p.accent);
        expectLabel(frame, 133, 39, "CLIP", p.onAccent, p.accent);
        expectMessage(frame, 185, "CAPTURE FAILED", p);
    }
}
} // namespace
int main() {
    historyAndMarkers();
    controlsAndErrorRecovery();
    rankedPeaks();
    isoMarkerAndFrozenFault();
    toolbarEdges();
    std::cout << "Spectrum UI controls, markers, capture history, freeze, hold and error recovery passed\n";
}
