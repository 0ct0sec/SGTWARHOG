#include "warhog/keyboard.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <set>
#include <string>

using warhog::ui::SoftKeyboard;
using Result = SoftKeyboard::Result;
using Frame = std::array<uint16_t, warhog::ui::Width * warhog::ui::Height + 2>;
static Frame frame(const SoftKeyboard& keyboard, bool daylight = false) {
    Frame data{};
    data.front() = data.back() = 0xBEEF;
    warhog::ui::Canvas canvas(data.data() + 1);
    canvas.setDaylight(daylight);
    keyboard.render(canvas);
    assert(data.front() == 0xBEEF && data.back() == 0xBEEF);
    return data;
}
static void tap(SoftKeyboard& keyboard, int x, int y) {
    assert(keyboard.touch(x, y) == Result::None);
}
int main() {
    // Recon, saved profiles and the keyboard count the same display cells.
    // Check the rendered pixels, including clipping and invalid imported bytes.
    {
        const auto checkText = [](std::string_view input, int cells, const char* expectedText) {
            constexpr int width = 60;
            std::array<uint16_t, width * 8> actual{}, expected{};
            warhog::ui::Canvas canvas(actual.data(), width, 8), reference(expected.data(), width, 8);
            warhog::ui::theme::drawText(canvas, 0, 0, input, cells, 0xffff);
            reference.text(0, 0, expectedText, 0xffff);
            assert(actual == expected);
        };
        checkText(u8"Aż豚🐷Z", 5, "A???Z");
        checkText(u8"Aż豚🐷Z", 4, "A?..");
        checkText(std::string_view("A\0B", 3), 3, "A?B");
        checkText("A\xE0\x80\x80Z", 5, "A???Z");
        checkText("A\xED\xA0\x80Z", 5, "A???Z");
        checkText("A\xF4\x90\x80\x80Z", 6, "A????Z");
        checkText("A\xF0\x9F", 3, "A??");
    }
    SoftKeyboard keyboard;
    assert(!keyboard.active());
    tap(keyboard, 6, 40);
    keyboard.start("WI-FI SSID", "", 32);
    // Exact edges and the three-pixel donor gaps must agree with drawing.
    for (const auto& p : {std::array<int, 2>{-1, 40}, {320, 40}, {6, -1}, {6, 240},
                          {5, 40}, {34, 40}, {36, 40}, {6, 39}, {6, 77}, {6, 79},
                          {54, 200}, {56, 200}, {255, 200}, {257, 200}, {258, 237}})
        tap(keyboard, p[0], p[1]);
    assert(keyboard.value().empty());
    tap(keyboard, 6, 40);
    tap(keyboard, 33, 76);
    tap(keyboard, 37, 40);
    assert(keyboard.value() == "112");
    const auto keys = frame(keyboard);
    assert(keys[1 + 40 * 320 + 6] == warhog::ui::Black);
    assert(keys[1 + 40 * 320 + 9] == warhog::ui::Classic.edge);
    assert(keys[1 + 40 * 320 + 34] == warhog::ui::Black);
    assert(keys[1 + 77 * 320 + 6] == warhog::ui::Black);
    tap(keyboard, 57, 200);
    assert(keyboard.value() == "11");
    assert(keyboard.touch(207, 200) == Result::Accepted);
    assert(!keyboard.active() && keyboard.value() == "11");
    tap(keyboard, 6, 40);
    assert(keyboard.value() == "11");

    // Collect the actual touch outputs, not just the static row definitions.
    keyboard.start("ASCII", "", 200);
    std::set<char> available;
    for (int page = 0; page < 3; ++page) {
        const int lengths[] = {10, 10, 9, page == 2 ? 3 : 8};
        for (int row = 0; row < 4; ++row) {
            const int left = (320 - (lengths[row] * 28 + (lengths[row] - 1) * 3)) / 2;
            for (int i = 0; i < lengths[row]; ++i) {
                tap(keyboard, left + i * 31 + 14, 40 + row * 40 + 18);
                available.insert(keyboard.value().back());
            }
        }
        tap(keyboard, 6, 200);
    }
    tap(keyboard, 108, 200);
    available.insert(keyboard.value().back());
    assert(available.size() == 95);
    for (int ch = 32; ch <= 126; ++ch) assert(available.count(static_cast<char>(ch)) == 1);
    tap(keyboard, 6, 80);
    assert(keyboard.value().back() == 'q'); // full cycle returns to lower

    const std::string external = "saved";
    keyboard.start("PASSWORD", external, 6, true);
    tap(keyboard, 6, 40);
    tap(keyboard, 37, 40);
    assert(keyboard.value() == "saved1");
    assert(keyboard.touch(305, 236) == Result::Cancelled);
    assert(!keyboard.active() && keyboard.value().empty() && external == "saved");
    keyboard.start("EMPTY", "abc", 0);
    tap(keyboard, 6, 40);
    tap(keyboard, 57, 200);
    assert(keyboard.value().empty());
    frame(keyboard);

    // An imported SSID keeps complete code points when bounded or backspaced.
    const std::string unicode = "A\xC5\xBC\xF0\x9F\x90\xB7";
    keyboard.start("SSID", unicode, 6);
    assert(keyboard.value() == "A\xC5\xBC");
    keyboard.start("SSID", unicode, 32);
    tap(keyboard, 57, 200);
    assert(keyboard.value() == "A\xC5\xBC");
    tap(keyboard, 57, 200);
    assert(keyboard.value() == "A");
    tap(keyboard, 57, 200);
    tap(keyboard, 57, 200);
    assert(keyboard.value().empty());
    keyboard.start("SSID", std::string("A\x80", 2), 32);
    tap(keyboard, 57, 200);
    assert(keyboard.value() == "A");

    // All 25 glyphs and the caret fit. The scroll arrow first appears on glyph 26.
    keyboard.start("SSID", std::string(25, 'a'), 32);
    const auto entireValue = frame(keyboard);
    const int arrow = 1 + 28 * warhog::ui::Width + 8;
    assert(entireValue[arrow] != warhog::ui::Classic.accent);
    tap(keyboard, 6, 40);
    assert(frame(keyboard)[arrow] == warhog::ui::Classic.accent);

    // The tail of a g, a p or a comma ends on the row above the field's rule. The rule
    // runs whole under the entry, and the caret marks the next cell on the same two rows.
    for (const bool daylight : {false, true}) {
        SoftKeyboard field;
        const auto& palette = daylight ? warhog::ui::Daylight : warhog::ui::Classic;
        field.start("SSID", "gypsy;,q", 32);
        const auto tails = frame(field, daylight);
        auto pixel = [&](int x, int y) { return tails[1 + y * 320 + x]; };
        for (int x = 4; x < 316; ++x) assert(pixel(x, 37) == palette.edge);
        int onTailRows = 0, aboveCaps = 0;
        for (int x = 8; x < 8 + 8 * 12; ++x) {
            onTailRows += pixel(x, 35) == palette.text && pixel(x, 36) == palette.text;
            aboveCaps += pixel(x, 20) == palette.text;
        }
        assert(onTailRows >= 14 && aboveCaps == 0); // every one of the seven tails, and none of them cut
        assert(pixel(8 + 8 * 12, 35) == palette.accent && pixel(8 + 8 * 12, 36) == palette.accent);
        field.start("SSID", "TALL", 32);
        const auto caps = frame(field, daylight);
        assert(caps[1 + 21 * 320 + 8] == palette.text && caps[1 + 34 * 320 + 12] == palette.text);
        assert(caps[1 + 35 * 320 + 12] == palette.panel);
    }

    keyboard.start("TOKEN", "secretA", 64, true);
    const auto masked = frame(keyboard);
    tap(keyboard, 266, 0);
    const auto visible = frame(keyboard);
    assert(masked != visible);
    tap(keyboard, 315, 19);
    assert(frame(keyboard) == masked);
    tap(keyboard, 316, 19); // reveal's outer boundary cannot toggle
    assert(frame(keyboard) == masked);
    tap(keyboard, 6, 200); // page state is reset on a fresh edit
    keyboard.start("TOKEN", "secretB", 64, true);
    assert(frame(keyboard) == masked); // same-length secret content is not painted
    tap(keyboard, 6, 80);
    assert(keyboard.value() == "secretBq");

    keyboard.start("LONG TOKEN HEADING THAT MUST NOT OVERLAP THE COUNT", std::string(64, 'a'), 64, true);
    const auto full = frame(keyboard);
    // The same dashed edge marks unavailable character, space and backspace
    // keys in both schemes. Backspace becomes available after typing.
    for (const bool daylight : {false, true}) {
        SoftKeyboard field;
        const auto& palette = daylight ? warhog::ui::Daylight : warhog::ui::Classic;
        field.start("SSID", "", 1);
        auto pixel = [](const Frame& image, int x, int y) { return image[1 + y * 320 + x]; };
        const auto empty = frame(field, daylight);
        assert(pixel(empty, 10, 76) == palette.edge && pixel(empty, 11, 45) == palette.panel);
        assert(pixel(empty, 64, 200) == palette.background);
        tap(field, 6, 40);
        const auto filled = frame(field, daylight);
        assert(pixel(filled, 10, 76) == palette.edge && pixel(filled, 14, 76) == palette.background);
        assert(pixel(filled, 64, 200) == palette.edge && pixel(filled, 115, 200) == palette.background);
        tap(field, 57, 200);
        assert(frame(field, daylight) == empty);
    }
    // A full field shows its byte count as an inverse tag left of the reveal button.
    const int tag = 1 + 5 * warhog::ui::Width + 214;
    assert(full[tag] == warhog::ui::Classic.accent);
    tap(keyboard, 6, 40);
    assert(frame(keyboard) == full && keyboard.value().size() == 64);
    tap(keyboard, 57, 200);
    assert(frame(keyboard) != full && keyboard.value().size() == 63);
    assert(frame(keyboard)[tag] == warhog::ui::Black);
    assert(keyboard.touch(254, 236) == Result::Accepted);
    keyboard.start(nullptr, keyboard.value(), 63); // accepted value can be reused
    assert(keyboard.value() == std::string(63, 'a'));
    keyboard.stop();
    assert(!keyboard.active() && keyboard.value().empty());
    std::cout << "Keyboard checks passed: Pancetta geometry, ASCII pages, draft isolation, UTF-8 bounds, secret masking\n";
}
