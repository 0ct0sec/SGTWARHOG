#include "warhog/fpv_ui.hpp"
#include "warhog/mode_menu.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <vector>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height>;

namespace {
// Neither palette nor the gray ramp holds this color.
constexpr uint16_t Beneath = 0x1234;
constexpr int HeaderH = 36, RailY = 200, KeyX = 292, KeyY = 17;

uint16_t at(const Frame& f, int x, int y) { return f[y * Width + x]; }
bool sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py = y; py < y + h; ++py)
        for (int px = x; px < x + w; ++px)
            if (at(a, px, py) != at(b, px, py)) return false;
    return true;
}
bool gray(uint16_t c) { return (c >> 11) == (c & 31) && ((c >> 5) & 63) >> 1 == (c & 31); }

// A picture no page element resembles: a ramp across, stepped down the panel.
void drawPicture(Canvas& c) {
    uint8_t row[FpvUi::PictureColumns];
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t((x * 2 + y) & 255);
        FpvUi::drawRow(c, y, row);
    }
}

void checkRows() {
    // Guard words either side of the panel catch a row drawn outside it.
    std::vector<uint16_t> memory(Width * Height + 2 * Width, Beneath);
    Canvas c(memory.data() + Width);
    const auto pixel = [&](int x, int y) { return memory[Width + y * Width + x]; };
    uint8_t row[FpvUi::PictureColumns];
    for (const int y : {0, 117, Height - 1}) {
        std::fill(memory.begin(), memory.end(), Beneath);
        std::memset(row, 255, sizeof(row));
        FpvUi::drawRow(c, y, row);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0xFFFF);
        std::memset(row, 0, sizeof(row));
        FpvUi::drawRow(c, y, row);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0);
        std::memset(row, 255, sizeof(row));
        FpvUi::drawRow(c, y, row);
        FpvUi::drawRow(c, y, nullptr);
        for (int x = 0; x < Width; ++x) assert(pixel(x, y) == 0);
        // Nothing but that row was written.
        for (int other = -1; other <= Height; ++other)
            if (other != y)
                for (int x = 0; x < Width; ++x) assert(memory[Width + other * Width + x] == Beneath);
    }
    std::fill(memory.begin(), memory.end(), Beneath);
    FpvUi::drawRow(c, -1, row);
    FpvUi::drawRow(c, Height, row);
    for (const uint16_t word : memory) assert(word == Beneath);

    // A row spread for the panel is the row a frame gets.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t(x * 37 + 11);
    uint16_t spread[Width + 2] = {Beneath};
    spread[Width + 1] = Beneath;
    FpvUi::spreadRow(spread + 1, row);
    FpvUi::drawRow(c, 9, row);
    for (int x = 0; x < Width; ++x) assert(spread[x + 1] == pixel(x, 9));
    FpvUi::spreadRow(spread + 1, nullptr);
    for (int x = 0; x < Width; ++x) assert(spread[x + 1] == 0);
    assert(spread[0] == Beneath && spread[Width + 1] == Beneath);
    // A row sent straight to the panel is that row with each pixel's bytes exchanged, for
    // any brightness curve: every pair of levels in every blend, then rows of noise.
    using Curve = uint8_t (*)(uint8_t);
    const Curve curves[] = {[](uint8_t v) { return v; },
                            [](uint8_t v) { return uint8_t(v < 64 ? 0 : v > 213 ? 255 : (v - 64) * 255 / 149); },
                            [](uint8_t v) { return uint8_t(255 - v); }};
    uint32_t noise = 12345;
    for (const Curve curve : curves) {
        const FpvPanelRows panel(curve);
        uint8_t samples[FpvUi::PictureColumns], levels[FpvUi::PictureColumns];
        const auto check = [&] {
            for (int x = 0; x < FpvUi::PictureColumns; ++x) levels[x] = curve(samples[x]);
            uint16_t sent[Width + 2] = {Beneath}, drawn[Width];
            sent[Width + 1] = Beneath;
            panel.spread(sent + 1, samples);
            FpvUi::spreadRow(drawn, levels);
            for (int x = 0; x < Width; ++x) assert(sent[x + 1] == uint16_t((drawn[x] << 8) | (drawn[x] >> 8)));
            assert(sent[0] == Beneath && sent[Width + 1] == Beneath);
        };
        for (int a = 0; a < 256; ++a) {
            for (int first = 0; first < 256; first += FpvUi::PictureColumns / 2) {
                for (int x = 0; x < FpvUi::PictureColumns; ++x) samples[x] = uint8_t(x & 1 ? first + x / 2 : a);
                check();
            }
        }
        for (int row = 0; row < 64; ++row) {
            for (auto& sample : samples) sample = uint8_t((noise = noise * 1664525u + 1013904223u) >> 24);
            check();
        }
        uint16_t sent[Width + 2] = {Beneath};
        sent[Width + 1] = Beneath;
        panel.spread(sent + 1, nullptr);
        for (int x = 0; x < Width; ++x) assert(sent[x + 1] == 0);
        assert(sent[0] == Beneath && sent[Width + 1] == Beneath);
    }
    // A rising line stays rising across the panel, in grays, from its first level to its last.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = uint8_t(x * 2);
    FpvUi::drawRow(c, 9, row);
    assert(pixel(0, 9) == 0 && (pixel(Width - 1, 9) & 31) == (254 >> 3));
    for (int x = 0; x < Width; ++x) {
        assert(gray(pixel(x, 9)));
        if (x) assert((pixel(x, 9) & 31) >= (pixel(x - 1, 9) & 31));
    }
    // A column between two samples takes both by its distance from each: five columns
    // for every two samples, at 0, 0.4, 0.8, 1.2 and 1.6 samples from the first.
    for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = x & 1 ? 250 : 0;
    FpvUi::drawRow(c, 9, row);
    const auto shade = [](unsigned v) { return uint16_t(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3)); };
    for (int x = 0; x + 5 < Width; x += 5) {
        assert(pixel(x, 9) == shade(0) && pixel(x + 1, 9) == shade(100) && pixel(x + 2, 9) == shade(200));
        assert(pixel(x + 3, 9) == shade(200) && pixel(x + 4, 9) == shade(100));
    }
    // An edge between two samples lands where the samples are: 2.5 columns each.
    for (const int edge : {1, 2, 63, 64, 126, 127}) {
        for (int x = 0; x < FpvUi::PictureColumns; ++x) row[x] = x < edge ? 0 : 255;
        FpvUi::drawRow(c, 9, row);
        const int column = edge * 5 / 2;
        for (int x = 0; x < Width; ++x) {
            if (x < column - 3) assert(pixel(x, 9) == 0);
            if (x > column + 2) assert(pixel(x, 9) == 0xFFFF);
            if (x) assert(pixel(x, 9) >= pixel(x - 1, 9));
        }
    }
}

struct Wording { FpvStatus status; const char* message; const char* hint; };

void checkWaitingPage(bool daylight) {
    Frame frame, expected;
    Canvas c(frame.data()), reference(expected.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    FpvStatus waiting, searching, fault;
    searching.searching = true;
    searching.band = 'R'; searching.channel = 8; searching.mhz = 5917;
    fault.fault = "RECEIVER INIT FAILED";
    const Wording pages[] = {
        {waiting, "WAITING FOR VIDEO SYNC", "FIND SEARCHES ALL 40 CHANNELS."},
        {searching, "SEARCHING FOR ANALOG VIDEO", "STOP KEEPS THIS CHANNEL."},
        {fault, "RECEIVER INIT FAILED", "BACK RETURNS TO THE MODE YOU CAME FROM."},
    };
    for (const auto& page : pages) {
        const FpvStatus& s = page.status;
        FpvUi ui;
        frame.fill(Beneath);
        ui.render(c, s);
        // The page is whole: nothing of what was on the panel before shows through.
        for (const uint16_t word : frame) assert(word != Beneath);
        assert(ui.controlsVisible(s));
        expected.fill(p.background);
        theme::drawMessage(reference, 106, page.message);
        reference.text(15, 124, page.hint, p.secondary);
        assert(sameRegion(frame, expected, 0, HeaderH, Width, RailY - HeaderH));
        // The header names the channel beside BACK, and shows no standard without a picture.
        reference.fillRect(0, 0, Width, HeaderH, p.panel);
        reference.fillRect(0, HeaderH - 1, Width, 1, p.edge);
        reference.text(theme::Margin, 5, "ANALOG FPV  5.8 GHz", p.muted);
        char title[24];
        std::snprintf(title, sizeof(title), "%c%u  %u MHz", s.band, unsigned(s.channel), unsigned(s.mhz));
        theme::drawHeading(reference, title, 18);
        theme::drawButton(reference, ModeMenu::KeyX, 4, ModeMenu::KeyWidth, 27, "BACK", true, false, true);
        assert(sameRegion(frame, expected, 0, 0, Width, HeaderH));
        // The rail tunes, and FIND reads STOP on a filled tab while the search runs.
        if (s.fault) {
            for (int y = RailY; y < Height; ++y)
                for (int x = 0; x < Width; ++x) assert(at(frame, x, y) == p.background);
        } else {
            const theme::RailItem rail[] = {{0, "BAND"}, {80, "CH -"}, {160, "CH +"},
                                            {240, s.searching ? "STOP" : "FIND", s.searching}};
            theme::drawRail(reference, RailY, rail, 4);
            assert(sameRegion(frame, expected, 0, RailY, Width, Height - RailY));
            assert((at(frame, 280, RailY + 8) == p.accent) == s.searching);
        }
        // The header's rows are the page's, and the rail's while there is a rail.
        assert(ui.pictureRows(s).first == HeaderH && ui.pictureRows(s).end == (s.fault ? Height : RailY));
        for (int y = 0; y < Height; ++y) assert(ui.coversRow(y, s) == (y < HeaderH || (y >= RailY && !s.fault)));
        // A tap on the page itself does nothing, and the header and rail stay.
        for (const auto [x, y] : {std::pair{160, 120}, {20, 60}, {300, 190}, {100, 10}, {271, 17}}) {
            assert(ui.touch(x, y, s) == FpvAction::None && ui.controlsVisible(s));
        }
        // They are still there for a picture that arrives before the next frame is drawn.
        FpvStatus arrived = s;
        arrived.standard = 1;
        arrived.fault = nullptr;
        assert(ui.controlsVisible(arrived));
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::Back);
        const FpvAction cells[] = {FpvAction::Band, FpvAction::Previous, FpvAction::Next, FpvAction::Find};
        for (int x = 0; x < Width; ++x) {
            const FpvAction wanted = s.fault ? FpvAction::None : cells[x / 80];
            assert(ui.touch(x, RailY, s) == wanted && ui.touch(x, Height - 1, s) == wanted);
            assert(ui.touch(x, RailY - 1, s) == FpvAction::None);
        }
        // Off the panel is nobody's.
        for (const auto [x, y] : {std::pair{-1, 210}, {Width, 210}, {292, -1}, {40, Height}})
            assert(ui.touch(x, y, s) == FpvAction::None);
    }
}

void checkPicturePage(bool daylight) {
    Frame frame, picture, expected;
    Canvas c(frame.data()), reference(expected.data()), plain(picture.data());
    c.setDaylight(daylight);
    reference.setDaylight(daylight);
    const auto& p = c.palette();
    drawPicture(plain);
    for (const uint8_t standard : {uint8_t(1), uint8_t(2)}) {
        FpvStatus s;
        s.standard = standard;
        FpvUi ui;
        frame = picture;
        ui.render(c, s);
        // The picture shows between the header and the rail, untouched.
        assert(sameRegion(frame, picture, 0, HeaderH, Width, RailY - HeaderH));
        expected = picture;
        reference.fillRect(0, 0, Width, HeaderH, p.panel);
        reference.fillRect(0, HeaderH - 1, Width, 1, p.edge);
        reference.text(theme::Margin, 5, "ANALOG FPV  5.8 GHz", p.muted);
        theme::drawHeading(reference, "F4  5800 MHz", 18);
        theme::drawBadge(reference, ModeMenu::BesideKey, 20, standard == 2 ? "NTSC" : "PAL");
        theme::drawButton(reference, ModeMenu::KeyX, 4, ModeMenu::KeyWidth, 27, "BACK", true, false, true);
        const theme::RailItem rail[] = {{0, "BAND"}, {80, "CH -"}, {160, "CH +"}, {240, "FIND"}};
        theme::drawRail(reference, RailY, rail, 4);
        assert(frame == expected);
        // No picture row shows through the header or the rail.
        for (int y = 0; y < Height; ++y)
            if (y < HeaderH || y >= RailY)
                for (int x = 0; x < Width; ++x) assert(!gray(at(frame, x, y)) || at(frame, x, y) == p.background);

        // The rows under the header and the rail are the page's. The rest are the picture's.
        for (int y = 0; y < Height; ++y) assert(ui.coversRow(y, s) == (y < HeaderH || y >= RailY));
        assert(ui.pictureRows(s).first == HeaderH && ui.pictureRows(s).end == RailY);
        // The header's readout takes no tap. A tap on the picture puts the header and rail away.
        assert(ui.touch(100, 10, s) == FpvAction::None && ui.controlsVisible(s));
        assert(ui.touch(160, 120, s) == FpvAction::None && !ui.controlsVisible(s));
        frame = picture;
        ui.render(c, s);
        assert(frame == picture);
        for (int y = 0; y < Height; ++y) assert(!ui.coversRow(y, s));
        assert(ui.pictureRows(s).first == 0 && ui.pictureRows(s).end == Height);
        // With them away the whole panel is picture: a tap where a key was only brings them back.
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::None && ui.controlsVisible(s));
        ui.touch(160, 120, s);
        assert(ui.touch(40, 220, s) == FpvAction::None && ui.controlsVisible(s));
        ui.touch(160, 120, s);
        assert(ui.touch(160, 120, s) == FpvAction::None && ui.controlsVisible(s));
        // Shown again, the keys act.
        assert(ui.touch(KeyX, KeyY, s) == FpvAction::Back);
        assert(ui.touch(40, 220, s) == FpvAction::Band && ui.touch(120, 220, s) == FpvAction::Previous);
        assert(ui.touch(200, 220, s) == FpvAction::Next && ui.touch(280, 220, s) == FpvAction::Find);
        assert(ui.controlsVisible(s));

        // A picture that is lost while they were away brings them back, and they stay
        // when it returns.
        ui.touch(160, 120, s);
        assert(!ui.controlsVisible(s));
        FpvStatus lost = s;
        lost.standard = 0;
        assert(ui.controlsVisible(lost) && ui.touch(KeyX, KeyY, lost) == FpvAction::Back);
        frame.fill(Beneath);
        ui.render(c, lost);
        assert(at(frame, KeyX, KeyY) != Beneath && at(frame, 40, 220) != Beneath);
        assert(ui.controlsVisible(s));
    }
}

// Every channel's name fits the header beside the widest standard and BACK.
void checkTitles() {
    for (const char band : {'R', 'F', 'A', 'B', 'E'}) {
        for (unsigned channel = 1; channel <= 8; ++channel) {
            for (const unsigned mhz : {5645u, 5800u, 5888u, 5945u}) {
                char title[24];
                const int length = std::snprintf(title, sizeof(title), "%c%u  %u MHz", band, channel, mhz);
                assert(length > 0 && length < int(sizeof(title)));
                const int badge = 4 * 6 + 5;
                assert(theme::Margin + 10 + theme::labelWidth(title) + 6 <= ModeMenu::BesideKey - badge);
            }
        }
    }
}
} // namespace

int main() {
    checkRows();
    checkTitles();
    for (const bool daylight : {false, true}) {
        checkWaitingPage(daylight);
        checkPicturePage(daylight);
    }
    std::cout << "fpv ui tests passed\n";
}
