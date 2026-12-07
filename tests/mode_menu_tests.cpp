#include "warhog/mode_menu.hpp"
#include "warhog/ui.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <array>
#include <cassert>
#include <cctype>
#include <cstring>
#include <iostream>
#include <utility>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height>;
using Pick = ModeMenu::Pick;

// No palette holds this color, so a pixel of it is a pixel of the page underneath.
constexpr uint16_t Beneath = 0x1234;
// The key's place in a page's heading row and in the instrument's header, and the rows.
struct Box { int x, y, w, h; };
constexpr Box PageKey{272, 19, 40, 29}, HeaderKey{272, 4, 40, 27};
constexpr int RowX = 8, RowWidth = 304, RowHeight = 33, RowY[] = {96, 131, 166, 201};
constexpr int Top = 64, Heading = 74;
constexpr Mode Modes[] = {Mode::Wardrive, Mode::Vision, Mode::Spectrum, Mode::Fpv};
constexpr Pick Picks[] = {Pick::Wardrive, Pick::Vision, Pick::Spectrum, Pick::Fpv};
// A fifth entry no mode owns. The space under the last row would fall to it, and a
// sheet that read it would take that tap for a pick.
static const ModeRow Open[] = {{"FIRST LINE"}, {"SECOND LINE"}, {"THIRD LINE"}, {"FOURTH LINE"}, {"NO SUCH MODE"}};

static uint16_t at(const Frame& f, int x, int y) { return f[y * Width + x]; }
static void sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py = y; py < y + h; ++py)
        for (int px = x; px < x + w; ++px) assert(a[py * Width + px] == b[py * Width + px]);
}
static Box keyOf(ModeMenu::Place place) { return place == ModeMenu::Place::Page ? PageKey : HeaderKey; }

// MODE identifies the key at rest. CLOSE names its action while the sheet is up.
static void checkKey() {
    assert(ModeMenu::KeyX == PageKey.x && ModeMenu::KeyWidth == PageKey.w);
    assert(ModeMenu::BesideKey == PageKey.x - 8);
    for (const auto place : {ModeMenu::Place::Page, ModeMenu::Place::Header}) {
        const Box key = keyOf(place);
        for (bool daylight : {false, true}) {
            for (bool open : {false, true}) {
                Frame frame;
                frame.fill(Beneath);
                Canvas canvas(frame.data());
                canvas.setDaylight(daylight);
                const auto& p = canvas.palette();
                ModeMenu menu(place);
                if (open) assert(menu.touch(key.x + 20, key.y + 10, Mode::Wardrive, Open) == Pick::Taken);
                assert(menu.active() == open);
                menu.drawKey(canvas);
                for (int y = 0; y < Height; ++y)
                    for (int x = 0; x < Width; ++x)
                        if (at(frame, x, y) != Beneath)
                            assert(x >= key.x && x < key.x + key.w && y >= key.y && y < key.y + key.h);
                // The face is the shared control: outlined at rest, filled while the sheet is up.
                Frame expected;
                expected.fill(Beneath);
                Canvas reference(expected.data());
                reference.setDaylight(daylight);
                theme::drawControlSurface(reference, key.x, key.y, key.w, key.h, true, open);
                if (open) {
                    reference.text(key.x + 5, key.y + (key.h - 8) / 2, "CLOSE", p.onAccent);
                } else {
                    const int top = key.y + (key.h - 19) / 2;
                    for (int bar = 0; bar < 3; ++bar)
                        reference.fillRect(key.x + 13, top + bar * 3, 14, 2, p.secondary);
                    reference.text(key.x + 8, top + 11, "MODE", p.text);
                }
                sameRegion(frame, expected, 0, 0, Width, Height);
                assert(at(frame, key.x + 4, key.y + key.h / 2) == (open ? p.accent : p.panel));
            }
        }
        // Every corner of the key opens the sheet, and nothing beside it does.
        for (const auto [x, y] : {std::pair{key.x, key.y}, {key.x + key.w - 1, key.y},
                                  {key.x, key.y + key.h - 1}, {key.x + key.w - 1, key.y + key.h - 1}}) {
            ModeMenu menu(place);
            assert(menu.touch(x, y, Mode::Wardrive, Open) == Pick::Taken && menu.active());
        }
        for (const auto [x, y] : {std::pair{key.x - 1, key.y + 10}, {key.x + key.w, key.y + 10},
                                  {key.x + 20, key.y - 1}, {key.x + 20, key.y + key.h}, {160, 120}, {20, 215}}) {
            ModeMenu menu(place);
            assert(menu.touch(x, y, Mode::Wardrive, Open) == Pick::None && !menu.active());
        }
    }
}

// The sheet: the page shaded above it, a heading, and a row for each mode in one order.
static void checkSheet() {
    assert(ModeMenu::Top == Top);
    for (const auto place : {ModeMenu::Place::Page, ModeMenu::Place::Header}) {
        const Box key = keyOf(place);
        for (bool daylight : {false, true}) {
            for (const Mode here : Modes) {
                for (int closed = -1; closed < int(ModeCount); ++closed) {
                    ModeRow rows[ModeCount] = {Open[0], Open[1], Open[2], Open[3]};
                    if (closed >= 0) rows[closed].open = false;
                    Frame frame;
                    frame.fill(Beneath);
                    Canvas canvas(frame.data());
                    canvas.setDaylight(daylight);
                    const auto& p = canvas.palette();
                    ModeMenu menu(place);
                    menu.render(canvas, here, rows);
                    for (uint16_t pixel : frame) assert(pixel == Beneath); // Away, it draws nothing.
                    menu.touch(key.x + 1, key.y + 1, here, rows);
                    menu.render(canvas, here, rows);
                    // Above the sheet the page shows through every other pixel, but for the key.
                    for (int y = 0; y < Top; ++y)
                        for (int x = 0; x < Width; ++x) {
                            if (x >= key.x && x < key.x + key.w && y >= key.y && y < key.y + key.h) continue;
                            assert(at(frame, x, y) == (((x + y) & 1) ? Beneath : p.background));
                        }
                    assert(at(frame, key.x + 4, key.y + key.h / 2) == p.accent);
                    // Nothing of the page is left under the sheet, and it opens with a rule.
                    for (int y = Top; y < Height; ++y)
                        for (int x = 0; x < Width; ++x) assert(at(frame, x, y) != Beneath);
                    for (int x = 0; x < Width; ++x) assert(at(frame, x, Top) == p.edge);
                    Frame expected;
                    expected.fill(p.background);
                    Canvas reference(expected.data());
                    reference.setDaylight(daylight);
                    theme::drawHeading(reference, "MODE", Heading);
                    sameRegion(frame, expected, 0, Top + 1, Width, RowY[0] - Top - 1);
                    for (unsigned i = 0; i < ModeCount; ++i) {
                        const bool current = Modes[i] == here;
                        const bool open = current || rows[i].open;
                        const int y = RowY[i];
                        expected.fill(p.background);
                        theme::drawControlSurface(reference, RowX, y, RowWidth, RowHeight, open, current);
                        const uint16_t strong = !open ? p.muted : current ? p.onAccent : p.text;
                        const uint16_t quiet = !open ? p.muted : current ? p.onAccent : p.secondary;
                        theme::drawLabel(reference, 18, y + 4, ModeMenu::name(Modes[i]), strong);
                        reference.text(18, y + 22, rows[i].line, quiet);
                        if (current) reference.text(278, y + 13, "HERE", p.onAccent);
                        else if (open) theme::drawChevron(reference, 297, y + 12, p.accent);
                        sameRegion(frame, expected, 0, y, Width, RowHeight);
                        // Filled where the page already is, outlined where a tap goes, and
                        // broken-edged with no chevron where the way is closed.
                        assert(at(frame, RowX + 4, y + 16) == (current ? p.accent : open ? p.panel : p.background));
                        assert(at(frame, 301, y + 16) == (open ? p.accent : p.background));
                        if (open && !current) assert(at(frame, 300, y + 16) == p.panel);
                        // Two clear rows between one row and the next.
                        if (i + 1 < ModeCount)
                            for (int x = 0; x < Width; ++x)
                                assert(at(frame, x, y + RowHeight) == p.background && at(frame, x, y + RowHeight + 1) == p.background);
                    }
                    for (int y = RowY[3] + RowHeight; y < Height; ++y)
                        for (int x = 0; x < Width; ++x) assert(at(frame, x, y) == p.background);
                }
            }
        }
    }
    // The names are the same everywhere, in upper case, and fit beside the tag.
    for (const Mode mode : Modes) {
        const char* name = ModeMenu::name(mode);
        assert(*name && 18 + theme::labelWidth(name) < 278 - 12);
        for (; *name; ++name) assert(!std::islower(static_cast<unsigned char>(*name)));
    }
    assert(std::strcmp(ModeMenu::name(Mode::Wardrive), "WARDRIVE") == 0);
    assert(std::strcmp(ModeMenu::name(Mode::Vision), "VISION") == 0);
    assert(std::strcmp(ModeMenu::name(Mode::Spectrum), "SPECTRUM") == 0);
    assert(std::strcmp(ModeMenu::name(Mode::Fpv), "FPV VIDEO") == 0);
    // A line too long for its row is cut inside it. A missing one draws nothing.
    assert(18 + ModeMenu::LineCells * 6 <= RowX + RowWidth - 8);
    Frame frame;
    Canvas canvas(frame.data());
    const auto& p = canvas.palette();
    ModeMenu menu;
    const ModeRow longRows[ModeCount] = {{nullptr}, {"0123456789012345678901234567890123456789012345678901234567890123456789"}, {""}};
    menu.touch(PageKey.x + 1, PageKey.y + 1, Mode::Wardrive, longRows);
    menu.render(canvas, Mode::Wardrive, longRows);
    for (int y = RowY[1] + 22; y < RowY[1] + 30; ++y)
        for (int x = 18 + ModeMenu::LineCells * 6; x < RowX + RowWidth - 1; ++x) assert(at(frame, x, y) == p.panel);
    for (int y = RowY[0] + 21; y < RowY[0] + 31; ++y)
        for (int x = 18; x < 270; ++x) assert(at(frame, x, y) == p.accent);
}

static void checkTouch() {
    for (const auto place : {ModeMenu::Place::Page, ModeMenu::Place::Header}) {
        const Box key = keyOf(place);
        const int keyX = key.x + 20, keyY = key.y + 12;
        for (unsigned h = 0; h < ModeCount; ++h) {
            const Mode here = Modes[h];
            ModeMenu menu(place);
            const auto raise = [&] {
                if (!menu.active()) assert(menu.touch(keyX, keyY, here, Open) == Pick::Taken);
                assert(menu.active());
            };
            // Away, it leaves every tap but the key's to the page, the rows' places included.
            for (int y : RowY) assert(menu.touch(160, y + 10, here, Open) == Pick::None && !menu.active());
            // A second tap on the key puts the sheet away.
            raise();
            assert(menu.touch(keyX, keyY, here, Open) == Pick::Taken && !menu.active());
            // The page above the sheet, its margins and the gaps between rows take no tap.
            raise();
            for (const auto [x, y] : {std::pair{40, 30}, {160, 60}, {keyX, key.y + key.h}, {key.x - 1, keyY},
                                      {160, Top}, {30, Heading + 5}, {160, RowY[0] - 1},
                                      {160, RowY[0] + RowHeight}, {160, RowY[1] + RowHeight + 1},
                                      {RowX - 1, RowY[1] + 10}, {RowX + RowWidth, RowY[1] + 10},
                                      {160, RowY[2] + RowHeight}, {160, Height - 1}, {0, 0}, {Width - 1, 0}}) {
                assert(menu.touch(x, y, here, Open) == Pick::Taken && menu.active());
            }
            // The row of the mode the page is in changes nothing and puts the sheet away.
            assert(menu.touch(160, RowY[h] + 10, here, Open) == Pick::Taken && !menu.active());
            // It does so whatever it was given: that row is never closed.
            ModeRow shut[ModeCount] = {{"", false}, {"", false}, {"", false}, {"", false}};
            raise();
            assert(menu.touch(160, RowY[h] + 10, here, shut) == Pick::Taken && !menu.active());
            for (unsigned i = 0; i < ModeCount; ++i) {
                if (i == h) continue;
                // A closed row takes no tap and the sheet stays.
                raise();
                assert(menu.touch(160, RowY[i] + 10, here, shut) == Pick::Taken && menu.active());
                // An open one names its mode once, from corner to corner, and the sheet is away.
                for (const auto [x, y] : {std::pair{RowX, RowY[i]}, {RowX + RowWidth - 1, RowY[i] + RowHeight - 1}}) {
                    raise();
                    assert(menu.touch(x, y, here, Open) == Picks[i] && !menu.active());
                    assert(menu.touch(x, y, here, Open) == Pick::None);
                }
            }
            // close() puts it away from outside, as a page change does.
            raise();
            menu.close();
            assert(!menu.active() && menu.touch(160, RowY[0] + 10, here, Open) == Pick::None);
        }
    }
}

int main() {
    checkKey();
    checkSheet();
    checkTouch();
    std::cout << "mode_menu_tests: OK\n";
}
