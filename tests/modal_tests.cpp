#include "warhog/ui.hpp"
#include "../components/warhog_ui/ui_theme.hpp"
#include <array>
#include <cassert>
#include <cctype>
#include <cstring>
#include <iostream>
#include <string>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height>;

// The footer every confirmation uses, and the sheet's text column.
constexpr int ButtonY = 196, ButtonHeight = 40, ButtonWidth = 148, KeepX = 8, ProceedX = 164;
constexpr int TextX = 18, TextRight = 312;
// No palette holds this color, so a pixel of it is a pixel of the page underneath.
constexpr uint16_t Beneath = 0x1234;

static bool inButton(int x, int y, int left) {
    return x >= left && x < left + ButtonWidth && y >= ButtonY && y < ButtonY + ButtonHeight;
}
static void sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py = y; py < y + h; ++py)
        for (int px = x; px < x + w; ++px) assert(a[py * Width + px] == b[py * Width + px]);
}
static const Question Full{"FULL QUESTION?", "THE EFFECT", {"FIRST LINE.", "SECOND LINE."}, "KEEP", "GO"};
static const Question Bare{"BARE QUESTION?", nullptr, {nullptr, nullptr}, "KEEP", "GO"};

// Every question the product asks fits the sheet as worded.
static void checkWording() {
    assert(questions::Count >= 2);
    for (unsigned i = 0; i < questions::Count; ++i) {
        const Question& q = *questions::All[i];
        const size_t titleLength = std::strlen(q.title);
        assert(titleLength && q.title[titleLength - 1] == '?');
        assert(TextX + theme::labelWidth(q.title) <= TextRight);
        if (q.effect) assert(TextX + theme::labelWidth(q.effect) <= TextRight);
        for (const char* line : q.detail)
            if (line) assert(TextX + int(std::strlen(line)) * 6 <= TextRight);
        // Both answers are lettered large: five clear pixels either side of the label.
        for (const char* answer : {q.keep, q.proceed}) {
            assert(answer && *answer);
            assert(theme::labelWidth(answer) <= ButtonWidth - 10);
        }
        assert(std::strcmp(q.keep, q.proceed) != 0);
        // Panel lettering is upper case throughout.
        for (const char* text : {q.title, q.effect, q.detail[0], q.detail[1], q.keep, q.proceed})
            for (; text && *text; ++text) assert(!std::islower(static_cast<unsigned char>(*text)));
        // The top rail and the page's heading row stay in view above any question.
        Modal modal;
        modal.ask(q, "A SUBJECT");
        assert(modal.top() >= 48);
    }
}

static void checkSheet() {
    for (const Question* q : {&Full, &Bare, questions::All[0], questions::All[1]}) {
        for (bool daylight : {false, true}) {
            for (const char* subject : {"", "COFFEE_AND_POOR_DECISIONS"}) {
                for (bool canProceed : {true, false}) {
                    Frame frame;
                    frame.fill(Beneath);
                    Canvas canvas(frame.data());
                    canvas.setDaylight(daylight);
                    const auto& p = canvas.palette();
                    Modal modal;
                    modal.ask(*q, subject);
                    modal.render(canvas, canProceed);
                    const int top = modal.top();
                    assert(top > 0 && top < ButtonY);
                    // Above the sheet the page shows through every other pixel.
                    for (int y = 0; y < top; ++y)
                        for (int x = 0; x < Width; ++x)
                            assert(frame[y * Width + x] == (((x + y) & 1) ? Beneath : p.background));
                    // Nothing of the page is left under the sheet, and it opens with a rule.
                    for (int y = top; y < Height; ++y)
                        for (int x = 0; x < Width; ++x) assert(frame[y * Width + x] != Beneath);
                    for (int x = 0; x < Width; ++x) assert(frame[top * Width + x] == p.edge);
                    // The answers are the shared buttons: the one that changes nothing is
                    // filled, the other outlined, or broken-edged while it cannot be taken.
                    Frame expected;
                    expected.fill(p.background);
                    Canvas reference(expected.data());
                    reference.setDaylight(daylight);
                    theme::drawButton(reference, KeepX, ButtonY, ButtonWidth, ButtonHeight, q->keep, true, true);
                    theme::drawButton(reference, ProceedX, ButtonY, ButtonWidth, ButtonHeight, q->proceed,
                                      canProceed, false);
                    sameRegion(frame, expected, 0, ButtonY, Width, Height - ButtonY);
                    assert(frame[(ButtonY + 20) * Width + KeepX + 4] == p.accent);
                    assert(frame[(ButtonY + 20) * Width + ProceedX + 4] == (canProceed ? p.panel : p.background));
                    // The heading is the page heading, ten rows under the rule.
                    expected.fill(p.background);
                    theme::drawHeading(reference, q->title, top + 10);
                    sameRegion(frame, expected, 0, top + 1, Width, 20);
                }
            }
        }
    }
    // A question with fewer lines leaves more of the page in view, and a subject takes a row.
    Modal full, bare, named;
    full.ask(Full);
    bare.ask(Bare);
    named.ask(Full, "NAMED");
    assert(bare.top() > full.top() && full.top() > named.top());
    // Closed, it covers nothing and draws nothing.
    Modal closed;
    assert(!closed.active() && closed.top() == Height);
    Frame frame;
    frame.fill(Beneath);
    Canvas canvas(frame.data());
    closed.render(canvas);
    for (uint16_t pixel : frame) assert(pixel == Beneath);
}

static void checkAnswers() {
    Modal modal;
    assert(modal.touch(40, 215) == Modal::Answer::None);
    // Only the two answers answer. Every other pixel of the panel is taken and ignored.
    modal.ask(Full);
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            if (inButton(x, y, KeepX) || inButton(x, y, ProceedX)) continue;
            assert(modal.touch(x, y) == Modal::Answer::None && modal.active());
        }
    }
    for (int y : {-1, Height}) assert(modal.touch(40, y) == Modal::Answer::None && modal.active());
    // Each corner of each answer, and nothing a pixel outside it.
    for (int left : {KeepX, ProceedX}) {
        const auto answer = left == KeepX ? Modal::Answer::Keep : Modal::Answer::Proceed;
        for (int x : {left, left + ButtonWidth - 1}) {
            for (int y : {ButtonY, ButtonY + ButtonHeight - 1}) {
                modal.ask(Full);
                assert(modal.touch(x, y) == answer && !modal.active());
                assert(modal.touch(x, y) == Modal::Answer::None);
            }
        }
    }
    // While going ahead is not possible only the answer that changes nothing is taken.
    modal.ask(Full);
    assert(modal.touch(ProceedX + 70, ButtonY + 20, false) == Modal::Answer::None && modal.active());
    assert(modal.touch(ProceedX + 70, ButtonY + 20, true) == Modal::Answer::Proceed && !modal.active());
    modal.ask(Full);
    assert(modal.touch(KeepX + 70, ButtonY + 20, false) == Modal::Answer::Keep && !modal.active());
    modal.ask(Full);
    modal.close();
    assert(!modal.active() && modal.touch(KeepX + 70, ButtonY + 20) == Modal::Answer::None);
}

// The subject is display data from outside: a network name. It gets one row and no more.
static void checkSubject() {
    for (bool daylight : {false, true}) {
        const auto draw = [&](std::string_view subject, Frame& frame) {
            frame.fill(Beneath);
            Canvas canvas(frame.data());
            canvas.setDaylight(daylight);
            Modal modal;
            modal.ask(Full, subject);
            modal.render(canvas);
            return modal.top();
        };
        Frame named, plain, fitted;
        const int top = draw("Guest WiFi", named);
        // The subject stands on the card's first text row, in text ink, mixed case kept.
        const auto& p = daylight ? Daylight : Classic;
        Frame expected;
        expected.fill(p.panel);
        Canvas reference(expected.data());
        reference.setDaylight(daylight);
        reference.text(TextX, top + 41, "Guest WiFi", p.text);
        sameRegion(named, expected, TextX, top + 41, TextRight - TextX, 8);
        // A name longer than the row ends in two dots inside the card.
        const std::string longName(200, 'W');
        assert(draw(longName, fitted) == top);
        expected.fill(p.panel);
        reference.text(TextX, top + 41, (std::string(46, 'W') + "..").c_str(), p.text);
        sameRegion(fitted, expected, TextX, top + 41, TextRight - TextX, 8);
        for (int y = top + 41; y < top + 49; ++y)
            for (int x = TextRight - 6; x < Width; ++x) assert(fitted[y * Width + x] != p.text);
        // Bytes that are not text take one replacement cell each and reach nothing else.
        const char damaged[] = {'A', char(0xFF), char(0xC3), 'B', char(0x80), '\n', 'C'};
        draw(std::string_view(damaged, sizeof(damaged)), fitted);
        expected.fill(p.panel);
        reference.text(TextX, top + 41, "A??B??C", p.text);
        sameRegion(fitted, expected, TextX, top + 41, TextRight - TextX, 8);
        // Without a subject the same question is one row shorter and otherwise the same.
        assert(draw("", plain) == top + 14);
        sameRegion(named, plain, 0, ButtonY, Width, Height - ButtonY);
    }
}

int main() {
    checkWording();
    checkSheet();
    checkAnswers();
    checkSubject();
    std::cout << "modal contracts passed\n";
}
